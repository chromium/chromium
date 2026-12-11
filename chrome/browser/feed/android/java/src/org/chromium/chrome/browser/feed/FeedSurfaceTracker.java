// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.feed;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ObserverList;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.feed.componentinterfaces.SurfaceCoordinator;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap;
import org.chromium.chrome.browser.xsurface.ProcessScope;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;

/** Tracker class for various feed surfaces. */
@NullMarked
public class FeedSurfaceTracker implements SurfaceCoordinator.Observer {
    /** Feed surface tracker observer. */
    public interface Observer {
        // Called any time a Feed surface is opened.
        void surfaceOpened();
    }

    private static final ProfileKeyedMap<FeedSurfaceTracker> sTrackers =
            new ProfileKeyedMap<>(FeedSurfaceTracker::destroy);

    private final Profile mProfile;

    // We avoid attaching surfaces until after |startup()| is called. This ensures that the
    // correct sign-in state is used if attaching the surface triggers a fetch.
    private boolean mStartupCalled;

    private final ObserverList<Observer> mObservers = new ObserverList<>();

    // Tracks all the instances of FeedSurfaceCoordinator for this Profile.
    @VisibleForTesting @Nullable HashSet<SurfaceCoordinator> mCoordinators;

    /** Returns the {@link FeedSurfaceTracker} for the given {@link Profile}. */
    public static FeedSurfaceTracker getForProfile(Profile profile) {
        assert !profile.isOffTheRecord();
        return sTrackers.getForProfile(profile, FeedSurfaceTracker::new);
    }

    private FeedSurfaceTracker(Profile profile) {
        mProfile = profile;
    }

    private void destroy() {
        if (mCoordinators != null) {
            for (SurfaceCoordinator coordinator : mCoordinators) {
                coordinator.removeObserver(this);
            }
            mCoordinators.clear();
            mCoordinators = null;
        }
        mObservers.clear();
        mStartupCalled = false;
    }

    /**
     * @return the process scope for the feed.
     */
    public @Nullable ProcessScope getXSurfaceProcessScope() {
        return FeedServiceBridge.xSurfaceProcessScope();
    }

    /** Warms up the feed native components for this profile. */
    public void startup() {
        if (mStartupCalled) return;
        mStartupCalled = true;
        FeedServiceBridge.startup(mProfile);
        if (mCoordinators != null) {
            for (SurfaceCoordinator coordinator : mCoordinators) {
                coordinator.onSurfaceOpened();
            }
        }
    }

    public void addObserver(Observer observer) {
        mObservers.addObserver(observer);
    }

    public void removeObserver(Observer observer) {
        mObservers.removeObserver(observer);
    }

    boolean isStartupCalled() {
        return mStartupCalled;
    }

    void untrackSurface(SurfaceCoordinator coordinator) {
        if (mCoordinators == null) {
            return;
        }
        mCoordinators.remove(coordinator);
        coordinator.removeObserver(this);
    }

    void trackSurface(SurfaceCoordinator coordinator) {
        if (mCoordinators == null) {
            mCoordinators = new HashSet<>();
        }
        mCoordinators.add(coordinator);
        coordinator.addObserver(this);
    }

    /** Clears all inactive coordinators and resets account for {@code profile}, if tracked. */
    static void clearAllForProfile(Profile profile) {
        FeedSurfaceTracker tracker = sTrackers.getForProfile(profile);
        if (tracker != null) {
            tracker.clearAll();
        }
    }

    /** Clears all inactive coordinators and resets account. */
    public void clearAll() {
        if (mCoordinators == null) return;

        List<SurfaceCoordinator> activeCoordinators = new ArrayList<>();
        for (SurfaceCoordinator coordinator : mCoordinators) {
            if (coordinator.isActive()) activeCoordinators.add(coordinator);
        }

        for (SurfaceCoordinator coordinator : activeCoordinators) {
            coordinator.onSurfaceClosed();
        }

        ProcessScope processScope = getXSurfaceProcessScope();
        if (processScope != null) {
            processScope.resetAccount();
        }

        for (SurfaceCoordinator coordinator : activeCoordinators) {
            coordinator.onSurfaceOpened();
        }
    }

    @Override
    public void surfaceOpened() {
        for (Observer observer : mObservers) {
            observer.surfaceOpened();
        }
    }

    public static void resetForTesting() {
        sTrackers.destroy();
    }
}
