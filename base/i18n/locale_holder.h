// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_I18N_LOCALE_HOLDER_H_
#define BASE_I18N_LOCALE_HOLDER_H_

#include <type_traits>

#include "base/callback_list.h"
#include "base/component_export.h"
#include "base/i18n/language_tag.h"
#include "base/no_destructor.h"
#include "base/sequence_checker.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"

namespace base::i18n {

// ThreadSafeLocaleHolder is a thread-safe container for a single LanguageTag
// (locale). It allows any thread to safely read and write the active locale
// concurrently under an internal lock. This class is final and non-virtual.
class COMPONENT_EXPORT(LANGUAGE_TAG) ThreadSafeLocaleHolder final {
 public:
  using OnLocaleChangedCallbackList =
      base::RepeatingCallbackList<void(const LanguageTag&)>;

  // Constructs a holder initialized with the specified `initial_locale`.
  explicit ThreadSafeLocaleHolder(LanguageTag initial_locale);
  ~ThreadSafeLocaleHolder();

  // Returns the current LanguageTag. Safe to call concurrently from any thread.
  LanguageTag GetLocale() const;

  // Atomically updates the active locale to the specified `locale`. Safe to
  // call concurrently from any thread.
  void SetLocale(const LanguageTag& locale);

  // Registers `callback` to be run with the new locale whenever SetLocale() is
  // called. Safe to call concurrently from any thread. `callback` runs
  // synchronously on the thread calling SetLocale() while an internal lock is
  // held, so it must be cheap. It may call GetLocale(), but must not call
  // SetLocale() or RegisterOnLocaleChangedCallback().
  // Destroying the returned subscription is not synchronized with SetLocale(),
  // so it must outlive any concurrent SetLocale() call.
  base::CallbackListSubscription RegisterOnLocaleChangedCallback(
      OnLocaleChangedCallbackList::CallbackType callback);

 private:
  // Mutex protecting access to `locale_`.
  mutable base::Lock lock_;

  // The active locale value.
  LanguageTag locale_ GUARDED_BY(lock_);

  // Mutex protecting access to `on_locale_changed_callbacks_`. Separate from
  // `lock_` so that callbacks can call GetLocale(). Acquired before `lock_`
  // when both are held.
  base::Lock callbacks_lock_;

  OnLocaleChangedCallbackList on_locale_changed_callbacks_
      GUARDED_BY(callbacks_lock_);
};

// SequenceCheckedLocaleHolder is a locale container that restricts write
// operations (calls to SetLocale) to a single sequence (via SEQUENCE_CHECKER).
// However, it supports thread-safe GetLocale(), allowing multiple threads
// and sequences to safely and concurrently read the active locale.
class COMPONENT_EXPORT(LANGUAGE_TAG) SequenceCheckedLocaleHolder final {
 public:
  explicit SequenceCheckedLocaleHolder(LanguageTag initial_locale);
  ~SequenceCheckedLocaleHolder();

  // Returns the current LanguageTag. Safe to call concurrently from any thread.
  LanguageTag GetLocale() const;

  // Updates the current LanguageTag. Must only be called on the sequence that
  // this holder is bound to.
  void SetLocale(const LanguageTag& locale);

 private:
  SEQUENCE_CHECKER(sequence_checker_);
  ThreadSafeLocaleHolder holder_;
};

}  // namespace base::i18n

#endif  // BASE_I18N_LOCALE_HOLDER_H_
