// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.magic_stack;

import android.view.ViewGroup;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.segmentation_platform.InputContext;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;

/** The builder interface to build a module and its view. */
@NullMarked
public interface ModuleProviderBuilder {
    /**
     * Builds a module {@link ModuleProvider}. The module will be returned to the caller in the
     * onModuleBuiltCallback.
     *
     * @param moduleDelegate The magic stack which owns the module.
     * @param onModuleBuiltCallback The callback which is called when the module is built.
     * @return Whether a module is built successfully.
     */
    boolean build(ModuleDelegate moduleDelegate, Callback<ModuleProvider> onModuleBuiltCallback);

    /**
     * Creates a view for the module.
     *
     * @param parentView The parent view which holds the view of the module.
     * @return The view created.
     */
    ViewGroup createView(ViewGroup parentView);

    /**
     * Binds the given model and the view.
     *
     * @param model The instance of the {@link PropertyModel}.
     * @param view The instance of the {@link ViewGroup}.
     * @param propertyKey The {@link PropertyKey} to handle by the view.
     */
    void bind(PropertyModel model, ViewGroup view, PropertyKey propertyKey);

    /**
     * Returns the manual rank for this module, if applicable. Lower values appear first. Returns
     * null if not manually ordered.
     */
    default @Nullable Integer getManualRank() {
        return null;
    }

    /** Destroys the builder. This is called when ModuleRegistry is destroyed. */
    default void destroy() {}

    /**
     * Called when Chrome is paused (e.g. moved to the background). It allows the
     * ModuleProviderBuilder to do some cleanup.
     */
    default void onPauseWithNative() {}

    /**
     * Creates an instance of InputContext.
     *
     * @param profile The profile of the magic stack, which is a regular profile.
     */
    default @Nullable InputContext createInputContext(Profile profile) {
        return null;
    }

    /**
     * Returns whether the module can be built due to special restrictions, like location.
     *
     * @param profile The regular profile to check the eligibility for.
     */
    boolean isEligible(Profile profile);
}
