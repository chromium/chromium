// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.prefs;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** PrefService provides read and write access to native PrefService. */
@NullMarked
public class PrefService {
    private long mNativePrefServiceAndroid;

    @CalledByNative
    private static PrefService create(long nativePrefServiceAndroid) {
        return new PrefService(nativePrefServiceAndroid);
    }

    @CalledByNative
    private void clearNativePtr() {
        mNativePrefServiceAndroid = 0;
    }

    @CalledByNative
    private long getNativePointer() {
        return mNativePrefServiceAndroid;
    }

    @VisibleForTesting
    PrefService(long nativePrefServiceAndroid) {
        mNativePrefServiceAndroid = nativePrefServiceAndroid;
    }

    /**
     * Returns an in-memory {@link PrefService} instance for tests.
     *
     * <p>The returned instance stores preferences in an in-memory map rather than native prefs, so
     * it does not consult native {@code PrefRegistry} defaults or enforce registered pref types.
     * Unset keys default to type zero-values ({@code false}, {@code 0}, {@code 0.0}, {@code 0L},
     * {@code ""}), and policy/recommendation queries return {@code false}. {@link
     * PrefChangeRegistrar} observers are notified when a value changes.
     */
    public static PrefService createForTesting() {
        return new FakePrefServiceForTesting();
    }

    /**
     * @param preference The name of the preference.
     */
    public void clearPref(String preference) {
        PrefServiceJni.get().clearPref(mNativePrefServiceAndroid, preference);
    }

    /**
     * @param preference The name of the preference.
     */
    public boolean hasPrefPath(String preference) {
        return PrefServiceJni.get().hasPrefPath(mNativePrefServiceAndroid, preference);
    }

    /**
     * @param preference The name of the preference.
     * @return Whether the specified preference is enabled.
     */
    public boolean getBoolean(String preference) {
        return PrefServiceJni.get().getBoolean(mNativePrefServiceAndroid, preference);
    }

    /**
     * @param preference The name of the preference.
     * @param value The value the specified preference will be set to.
     */
    public void setBoolean(String preference, boolean value) {
        PrefServiceJni.get().setBoolean(mNativePrefServiceAndroid, preference, value);
    }

    /**
     * @param preference The name of the preference.
     * @return value The value of the specified preference.
     */
    public int getInteger(String preference) {
        return PrefServiceJni.get().getInteger(mNativePrefServiceAndroid, preference);
    }

    /**
     * @param preference The name of the preference.
     * @param value The value the specified preference will be set to.
     */
    public void setInteger(String preference, int value) {
        PrefServiceJni.get().setInteger(mNativePrefServiceAndroid, preference, value);
    }

    /**
     * @param preference The name of the preference.
     * @return value The value of the specified preference.
     */
    public double getDouble(String preference) {
        return PrefServiceJni.get().getDouble(mNativePrefServiceAndroid, preference);
    }

    /**
     * @param preference The name of the preference.
     * @param value The value the specified preference will be set to.
     */
    public void setDouble(String preference, double value) {
        PrefServiceJni.get().setDouble(mNativePrefServiceAndroid, preference, value);
    }

    /**
     * @param preference The name of the preference.
     * @return value The value of the specified preference.
     */
    public long getLong(String preference) {
        return PrefServiceJni.get().getLong(mNativePrefServiceAndroid, preference);
    }

    /**
     * @param preference The name of the preference.
     * @param value The value the specified preference will be set to.
     */
    public void setLong(String preference, long value) {
        PrefServiceJni.get().setLong(mNativePrefServiceAndroid, preference, value);
    }

    /**
     * @param preference The name of the preference.
     * @return value The value of the specified preference.
     */
    public String getString(String preference) {
        return PrefServiceJni.get().getString(mNativePrefServiceAndroid, preference);
    }

    /**
     * @param preference The name of the preference.
     * @param value The value the specified preference will be set to.
     */
    public void setString(String preference, String value) {
        PrefServiceJni.get().setString(mNativePrefServiceAndroid, preference, value);
    }

    /**
     * @param preference The name of a dictionary preference.
     * @param key The key in the dictionary.
     * @return The integer value of {@code key}, or 0 if it isn't set.
     */
    public int getDictionaryInteger(String preference, String key) {
        return PrefServiceJni.get()
                .getDictionaryInteger(mNativePrefServiceAndroid, preference, key);
    }

    /**
     * @param preference The name of a dictionary preference.
     * @param key The key in the dictionary.
     * @param value The value {@code key} will be set to.
     */
    public void setDictionaryInteger(String preference, String key, int value) {
        PrefServiceJni.get()
                .setDictionaryInteger(mNativePrefServiceAndroid, preference, key, value);
    }

    /**
     * @param preference The name of a dictionary preference.
     * @param key The key in the dictionary.
     * @return The long value of {@code key}, or 0 if it isn't set. Longs are stored as strings,
     *     like base::Int64ToValue().
     */
    public long getDictionaryLong(String preference, String key) {
        return PrefServiceJni.get().getDictionaryLong(mNativePrefServiceAndroid, preference, key);
    }

    /**
     * @param preference The name of a dictionary preference.
     * @param key The key in the dictionary.
     * @param value The value {@code key} will be set to.
     */
    public void setDictionaryLong(String preference, String key, long value) {
        PrefServiceJni.get().setDictionaryLong(mNativePrefServiceAndroid, preference, key, value);
    }

    /**
     * @param preference The name of the preference.
     * @return Whether the specified preference is managed.
     */
    public boolean isManagedPreference(String preference) {
        return PrefServiceJni.get().isManagedPreference(mNativePrefServiceAndroid, preference);
    }

    /**
     * @param preference The name of the preference.
     * @return Whether there is a recommended value for the specified preference.
     */
    public boolean hasRecommendation(String preference) {
        return PrefServiceJni.get().hasRecommendation(mNativePrefServiceAndroid, preference);
    }

    /**
     * @param preference The name of the preference.
     * @return Whether the specified preference's current value is the same as admin recommendation.
     */
    public boolean isFollowingRecommendation(String preference) {
        return PrefServiceJni.get()
                .isFollowingRecommendation(mNativePrefServiceAndroid, preference);
    }

    /**
     * @param preference The name of the preference.
     * @return Whether the specified preference's value is set by the admin recommendation. See
     *     PrefService::IsRecommended for details.
     */
    public boolean isRecommendedPreference(String preference) {
        return PrefServiceJni.get().isRecommendedPreference(mNativePrefServiceAndroid, preference);
    }

    /**
     * @param preference The name of the preference
     * @return Whether the specified preference is currently using its default value and has not
     *     been set by any higher-priority source (even with the same value).
     */
    public boolean isDefaultValuePreference(String preference) {
        return PrefServiceJni.get().isDefaultValuePreference(mNativePrefServiceAndroid, preference);
    }

    /** Returns a new {@link PrefChangeRegistrar} observing this PrefService. */
    public PrefChangeRegistrar createPrefChangeRegistrar() {
        return new PrefChangeRegistrar(this);
    }

    private static class FakePrefServiceForTesting extends PrefService {
        private final Map<String, Object> mValues = new HashMap<>();
        private final List<FakePrefChangeRegistrarForTesting> mRegistrars = new ArrayList<>();

        private FakePrefServiceForTesting() {
            super(0);
        }

        @Override
        public PrefChangeRegistrar createPrefChangeRegistrar() {
            FakePrefChangeRegistrarForTesting registrar = new FakePrefChangeRegistrarForTesting();
            mRegistrars.add(registrar);
            return registrar;
        }

        private void setValue(String preference, Object value) {
            if (value.equals(mValues.put(preference, value))) return;
            notifyRegistrars(preference);
        }

        private void notifyRegistrars(String preference) {
            for (FakePrefChangeRegistrarForTesting registrar : new ArrayList<>(mRegistrars)) {
                PrefChangeRegistrar.PrefObserver observer = registrar.mObservers.get(preference);
                if (observer != null) observer.onPreferenceChange();
            }
        }

        @Override
        public void clearPref(String preference) {
            if (mValues.remove(preference) == null) return;
            notifyRegistrars(preference);
        }

        @Override
        public boolean hasPrefPath(String preference) {
            return mValues.containsKey(preference);
        }

        @Override
        public boolean getBoolean(String preference) {
            return (Boolean) mValues.getOrDefault(preference, false);
        }

        @Override
        public void setBoolean(String preference, boolean value) {
            setValue(preference, value);
        }

        @Override
        public int getInteger(String preference) {
            return (Integer) mValues.getOrDefault(preference, 0);
        }

        @Override
        public void setInteger(String preference, int value) {
            setValue(preference, value);
        }

        @Override
        public double getDouble(String preference) {
            return (Double) mValues.getOrDefault(preference, 0.0);
        }

        @Override
        public void setDouble(String preference, double value) {
            setValue(preference, value);
        }

        @Override
        public long getLong(String preference) {
            return (Long) mValues.getOrDefault(preference, 0L);
        }

        @Override
        public void setLong(String preference, long value) {
            setValue(preference, value);
        }

        @Override
        public String getString(String preference) {
            return (String) mValues.getOrDefault(preference, "");
        }

        @Override
        public void setString(String preference, String value) {
            setValue(preference, value);
        }

        @Override
        public int getDictionaryInteger(String preference, String key) {
            return (Integer) getDictionary(preference).getOrDefault(key, 0);
        }

        @Override
        public void setDictionaryInteger(String preference, String key, int value) {
            setDictionaryValue(preference, key, value);
        }

        @Override
        public long getDictionaryLong(String preference, String key) {
            return (Long) getDictionary(preference).getOrDefault(key, 0L);
        }

        @Override
        public void setDictionaryLong(String preference, String key, long value) {
            setDictionaryValue(preference, key, value);
        }

        @SuppressWarnings("unchecked")
        private Map<String, Object> getDictionary(String preference) {
            return (Map<String, Object>) mValues.getOrDefault(preference, Map.of());
        }

        private void setDictionaryValue(String preference, String key, Object value) {
            Map<String, Object> dictionary = new HashMap<>(getDictionary(preference));
            dictionary.put(key, value);
            setValue(preference, dictionary);
        }

        @Override
        public boolean isManagedPreference(String preference) {
            return false;
        }

        @Override
        public boolean hasRecommendation(String preference) {
            return false;
        }

        @Override
        public boolean isFollowingRecommendation(String preference) {
            return false;
        }

        @Override
        public boolean isRecommendedPreference(String preference) {
            return false;
        }

        @Override
        public boolean isDefaultValuePreference(String preference) {
            return !mValues.containsKey(preference);
        }

        /** Notifies observers of changes to this fake's values, as native would. */
        private class FakePrefChangeRegistrarForTesting extends PrefChangeRegistrar {
            private final Map<String, PrefObserver> mObservers = new HashMap<>();

            @Override
            public void addObserver(String preference, PrefObserver observer) {
                assert !mObservers.containsKey(preference)
                        : "Only one observer should be added to each preference.";
                mObservers.put(preference, observer);
            }

            @Override
            public void removeObserver(String preference) {
                mObservers.remove(preference);
            }

            @Override
            public void destroy() {
                mRegistrars.remove(this);
                mObservers.clear();
            }
        }
    }

    @NativeMethods
    interface Natives {
        void clearPref(long nativePrefServiceAndroid, @JniType("std::string") String preference);

        boolean hasPrefPath(
                long nativePrefServiceAndroid, @JniType("std::string") String preference);

        boolean getBoolean(
                long nativePrefServiceAndroid, @JniType("std::string") String preference);

        void setBoolean(
                long nativePrefServiceAndroid,
                @JniType("std::string") String preference,
                boolean value);

        int getInteger(long nativePrefServiceAndroid, @JniType("std::string") String preference);

        void setInteger(
                long nativePrefServiceAndroid,
                @JniType("std::string") String preference,
                int value);

        double getDouble(long nativePrefServiceAndroid, @JniType("std::string") String preference);

        void setDouble(
                long nativePrefServiceAndroid,
                @JniType("std::string") String preference,
                double value);

        long getLong(long nativePrefServiceAndroid, @JniType("std::string") String preference);

        void setLong(
                long nativePrefServiceAndroid,
                @JniType("std::string") String preference,
                long value);

        @JniType("std::string")
        String getString(long nativePrefServiceAndroid, @JniType("std::string") String preference);

        void setString(
                long nativePrefServiceAndroid,
                @JniType("std::string") String preference,
                @JniType("std::string") String value);

        int getDictionaryInteger(
                long nativePrefServiceAndroid,
                @JniType("std::string") String preference,
                @JniType("std::string") String key);

        void setDictionaryInteger(
                long nativePrefServiceAndroid,
                @JniType("std::string") String preference,
                @JniType("std::string") String key,
                int value);

        long getDictionaryLong(
                long nativePrefServiceAndroid,
                @JniType("std::string") String preference,
                @JniType("std::string") String key);

        void setDictionaryLong(
                long nativePrefServiceAndroid,
                @JniType("std::string") String preference,
                @JniType("std::string") String key,
                long value);

        boolean isManagedPreference(
                long nativePrefServiceAndroid, @JniType("std::string") String preference);

        boolean hasRecommendation(
                long nativePrefServiceAndroid, @JniType("std::string") String preference);

        boolean isFollowingRecommendation(
                long nativePrefServiceAndroid, @JniType("std::string") String preference);

        boolean isRecommendedPreference(
                long nativePrefServiceAndroid, @JniType("std::string") String preference);

        boolean isDefaultValuePreference(
                long nativePrefServiceAndroid, @JniType("std::string") String preference);
    }
}
