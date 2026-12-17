// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.test.transit;

import static org.chromium.base.test.transit.Condition.whether;

import android.app.Activity;
import android.content.pm.ActivityInfo;
import android.content.res.Configuration;
import android.graphics.Rect;
import android.os.Build;
import android.view.View;
import android.view.Window;

import com.google.errorprone.annotations.CheckReturnValue;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.ArrayList;
import java.util.List;

/**
 * A major {@link ConditionalState}, a "screen" the app can be in. Only one can be active at a time.
 *
 * <p>A transit-layer class should be derived from it and instantiated.
 *
 * <p>As a {@link ConditionalState}, it has a defined lifecycle and must declare {@link Element}s
 * that determine its enter and exit {@link Condition}s.
 *
 * <p>Transitions should be done between Stations. The transit-layer derived class should expose
 * screen-specific methods for the test-layer to use.
 *
 * @param <HostActivityT> The activity this station is associate to.
 */
@NullMarked
public abstract class Station<HostActivityT extends Activity> extends ConditionalState {
    private static final String TAG = "Transit";
    private static int sLastStationId;

    private final int mId;
    private final List<ConditionalState> mDefaultChildren = new ArrayList<>();
    private final String mName;
    private final @Nullable Class<HostActivityT> mActivityClass;

    protected @Nullable ActivityElement<HostActivityT> mActivityElement;

    /**
     * Create a base station.
     *
     * @param activityClass the subclass of Activity this Station expects as an element. Expect no
     *     Activity if null.
     */
    protected Station(@Nullable Class<HostActivityT> activityClass) {
        mActivityClass = activityClass;
        mId = sLastStationId++;
        mName = String.format("<S%d: %s>", mId, getClass().getSimpleName());
        TrafficControl.notifyCreatedStation(this);

        if (mActivityClass != null) {
            mElements.declareActivity(mActivityClass);
        }
    }

    /**
     * Declare a child ({@link Facility} or {@link State}) that is entered together with this
     * Station in every Trip to it, with this Station as its parent if it has none.
     *
     * <p>Call before the Station is transitioned to, e.g. in its constructor. Passing the same
     * child explicitly in the Trip (e.g. via {@link TripBuilder#arriveAt(Station, Facility[])} or
     * {@link Outcome#and(State)}) is fine; it is entered once. Skip it on a specific Trip with
     * {@link Outcome#withoutDefaultChild(ConditionalState)}.
     */
    protected <ChildT extends ConditionalState> ChildT declareDefaultChild(ChildT child) {
        assertInPhase(Phase.NEW);
        assert child instanceof Facility<?> || child instanceof State
                : String.format(
                        "Default child of %s must be a Facility or State, not %s", this, child);
        child.assertInPhase(Phase.NEW);
        mDefaultChildren.add(child);
        return child;
    }

    List<ConditionalState> getDefaultChildren() {
        return mDefaultChildren;
    }

    /**
     * Returns the ACTIVE Facility of this Station that is an instance of |facilityClass|, or null
     * if there is none. Asserts there is at most one.
     */
    public <FacilityT extends Facility<?>> @Nullable FacilityT getActiveFacility(
            Class<FacilityT> facilityClass) {
        FacilityT found = null;
        for (ConditionalState child : getActiveChildren()) {
            if (!facilityClass.isInstance(child)) continue;
            assert found == null
                    : String.format(
                            "%s has more than one active %s: %s and %s",
                            getName(), facilityClass.getSimpleName(), found, child);
            found = facilityClass.cast(child);
        }
        return found;
    }

    @Override
    public String getName() {
        return mName;
    }

    @Override
    @Nullable ActivityElement<?> determineActivityElement() {
        return mActivityElement;
    }

    @Override
    @SuppressWarnings("unchecked")
    <T extends Activity> void onDeclaredActivityElement(ActivityElement<T> element) {
        assert mActivityElement == null
                : String.format(
                        "%s already declared an ActivityElement with id %s",
                        getName(), mActivityElement.getId());
        assert element.getActivityClass().equals(mActivityClass)
                : String.format(
                        "%s expected an ActivityElement of type %s but got %s",
                        getName(), mActivityClass, element.getActivityClass());
        mActivityElement = (ActivityElement<HostActivityT>) element;
    }

    /**
     * @return the self-incrementing id for logging purposes.
     */
    public int getId() {
        return mId;
    }

    void requireToBeInSameTask(Station<?> originStation) {
        assertInPhase(Phase.NEW);
        if (mActivityElement != null) {
            originStation.assertInPhase(Phase.ACTIVE);
            ActivityElement<? extends Activity> originActivityElement =
                    originStation.getActivityElement();
            if (originActivityElement != null) {
                Activity originActivity = originActivityElement.value();
                Class<?> declaredClass = mActivityElement.getActivityClass();
                Class<?> originClass = originActivity.getClass();
                // The origin Activity may be a subclass of the class this Station declares: a
                // second window is a ChromeTabbedActivity2, while the Station declares
                // ChromeTabbedActivity. Matching by exact class would skip it and then match the
                // first window, which is in a different task, so the transition could never
                // complete.
                if (!declaredClass.equals(originClass)
                        && declaredClass.isInstance(originActivity)) {
                    mActivityElement.allowSubclasses();
                }
                mActivityElement.requireToBeInSameTask(originActivity);
            } else {
                mActivityElement.requireNoParticularTask();
            }
        }
    }

    void requireToBeInNewTask() {
        assertInPhase(Phase.NEW);
        if (mActivityElement != null) {
            mActivityElement.requireToBeInNewTask();
        }
    }

    void requireToBeRecreatedInSameTask(Station<?> originStation) {
        assertInPhase(Phase.NEW);
        originStation.assertInPhase(Phase.ACTIVE);
        assert mActivityElement != null
                : String.format(
                        "%s must declare an ActivityElement to recreate an Activity", getName());
        ActivityElement<? extends Activity> originActivityElement =
                originStation.getActivityElement();
        assert originActivityElement != null
                : String.format(
                        "%s must have an ActivityElement to recreate its Activity",
                        originStation.getName());
        Activity originActivity = originActivityElement.value();
        Class<?> declaredClass = mActivityElement.getActivityClass();
        Class<?> originClass = originActivity.getClass();
        assert declaredClass.isInstance(originActivity)
                : String.format(
                        "%s's Activity %s is not an instance of %s's Activity class %s",
                        originStation.getName(),
                        originActivity,
                        getName(),
                        declaredClass.getCanonicalName());
        if (!declaredClass.equals(originClass)) {
            mActivityElement.allowSubclasses();
        }
        mActivityElement.requireToBeRecreatedInSameTask(originActivity);
    }

    /**
     * Resolve this Station's Activity to |activity| instead of searching for one by class.
     *
     * <p>Used when hopping on Public Transit: the caller already holds the Activity it is acting
     * on, and searching by class is ambiguous once a second window is open.
     */
    void requireActivityInstance(Activity activity) {
        assertInPhase(Phase.NEW);
        if (mActivityElement != null) {
            mActivityElement.requireInstance(activity);
        }
    }

    /** Get the activity element associate with this station, if there's any. */
    public @Nullable ActivityElement<HostActivityT> getActivityElement() {
        return mActivityElement;
    }

    /**
     * Returns the Activity matched to the ActivityCondition.
     *
     * <p>The element is only guaranteed to exist as long as the station is ACTIVE or in transition
     * triggers when it is already TRANSITIONING_FROM.
     */
    public HostActivityT getActivity() {
        assert mActivityElement != null
                : "Requesting an ActivityElement for a station with no host activity.";
        return mActivityElement.value();
    }

    /** Finish the activity associated with this station. */
    public void finishActivity() {
        assert mActivityElement != null;
        runTo(() -> getActivity().finish()).reachLastStop();
    }

    /**
     * Start a Trip that recreates the Activity associated with this Station via {@link
     * Activity#recreate()}.
     *
     * <p>The destination must be reached with {@link Outcome#inRecreatedActivity()}, e.g. {@code
     * station.recreateActivityTo().reach(Outcome.enter(destination).inRecreatedActivity())}.
     * Otherwise the destination matches the origin Activity, which is still RESUMED until the
     * relaunch posted by {@link Activity#recreate()} runs.
     *
     * @see Outcome#inRecreatedActivity()
     */
    @CheckReturnValue
    public TripBuilder recreateActivityTo() {
        assert mActivityElement != null;
        return runOnUiThreadTo(() -> getActivity().recreate());
    }

    /**
     * Creates a Condition fulfilled when this Station's Activity is on the display with
     * |displayId|.
     */
    @CheckReturnValue
    public Condition onDisplay(int displayId) {
        assert mActivityElement != null : "onDisplay() requires a Station with an Activity";
        return mActivityElement.onDisplay(displayId);
    }

    /**
     * Brings the task of the associated Activity to front and waits until it has focus and is on
     * top of overlapping application windows.
     */
    public void bringWindowToFront() {
        bringWindowToFront(/* possiblyAlreadyFulfilled= */ false);
    }

    /**
     * Brings the task of the associated Activity to front and waits until it has focus and is on
     * top of overlapping application windows.
     *
     * @param possiblyAlreadyFulfilled Whether the window may already have focus before bringing it
     *     to front.
     */
    public void bringWindowToFront(boolean possiblyAlreadyFulfilled) {
        assert mActivityElement != null;
        ActivityElement<HostActivityT> activityElement = mActivityElement;
        WindowOnTopCondition.runWithCondition(
                () -> {
                    Activity activity = activityElement.get();
                    Window window = activity != null ? activity.getWindow() : null;
                    return window != null ? window.getDecorView() : null;
                },
                windowOnTop -> {
                    TripBuilder trip = activityElement.bringWindowToFrontTo();
                    if (possiblyAlreadyFulfilled) {
                        trip = trip.withPossiblyAlreadyFulfilled();
                    }
                    trip.waitFor(
                            SimpleConditions.instrumentationThreadCondition(
                                    String.format("%s has window focus", getName()),
                                    activityElement,
                                    activity -> {
                                        Window window = activity.getWindow();
                                        return whether(
                                                window != null
                                                        && window.getDecorView().hasWindowFocus());
                                    }),
                            windowOnTop);
                });
    }

    /**
     * Rotates the activity to the given orientation and waits for the orientation and layout to
     * settle.
     *
     * @param orientation Either {@link Configuration#ORIENTATION_LANDSCAPE} or {@link
     *     Configuration#ORIENTATION_PORTRAIT}.
     */
    public void rotateTo(int orientation) {
        assert orientation == Configuration.ORIENTATION_LANDSCAPE
                        || orientation == Configuration.ORIENTATION_PORTRAIT
                : "Incorrect orientation supplied: " + orientation;
        int screenOrientation =
                orientation == Configuration.ORIENTATION_LANDSCAPE
                        ? ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE
                        : ActivityInfo.SCREEN_ORIENTATION_PORTRAIT;
        Condition settledCondition =
                UiThreadCondition.from(
                        "Station orientation and layout settled: " + orientation,
                        () -> checkRotationSettled(orientation));
        HostActivityT activity = getActivity();
        if (activity.getResources().getConfiguration().orientation == orientation) {
            noopTo().waitFor(settledCondition);
            return;
        }
        runTo(() -> activity.setRequestedOrientation(screenOrientation))
                .withPossiblyAlreadyFulfilled()
                .waitFor(settledCondition);
    }

    private ConditionStatus checkRotationSettled(int orientation) {
        HostActivityT activity = getActivity();
        if (activity.getResources().getConfiguration().orientation != orientation) {
            return Condition.notFulfilled("Orientation not updated yet");
        }
        View decorView = activity.getWindow().getDecorView();
        if (!areDecorBoundsSettled(activity, decorView, orientation)) {
            return Condition.notFulfilled("DecorView bounds not settled for configuration");
        }
        if (decorView.isLayoutRequested()) {
            return Condition.notFulfilled("DecorView layout pending");
        }
        return Condition.fulfilled();
    }

    private static boolean areDecorBoundsSettled(
            Activity activity, View decorView, int orientation) {
        int width = decorView.getWidth();
        int height = decorView.getHeight();
        if (width <= 0 || height <= 0) {
            return false;
        }
        // WindowMetrics#getBounds is available on API 30+ (Android R+). On API 30+, match the
        // decor view bounds directly against the window metrics for the configuration.
        // On API 29, compare aspect ratio against orientation to ensure the orientation
        // change dimensions have taken effect.
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            Rect bounds = activity.getWindowManager().getCurrentWindowMetrics().getBounds();
            if (!bounds.isEmpty()) {
                return width == bounds.width() && height == bounds.height();
            }
        }
        boolean isLandscape = orientation == Configuration.ORIENTATION_LANDSCAPE;
        return width != height && isLandscape == (width > height);
    }
}
