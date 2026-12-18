// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_CORE_BROWSER_GOOGLE_WEB_ACCOUNT_ALIGNMENT_RECORDER_H_
#define COMPONENTS_SIGNIN_CORE_BROWSER_GOOGLE_WEB_ACCOUNT_ALIGNMENT_RECORDER_H_

#include "base/memory/raw_ref.h"
#include "base/time/time.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_prefs.h"

static_assert(BUILDFLAG(ENABLE_DICE_SUPPORT));

class GaiaId;
class GURL;
class PrefRegistrySimple;
class PrefService;

namespace signin {

class IdentityManager;

// Tracks active UTC days per Google account on Google domain HTTPS URLs over a
// rolling 28-day window to inform account switching decisions. Stores coarse
// per-day bitmasks locally in `SigninPrefs` (per account) and profile prefs
// (for unparameterized non-Search signal coverage).
class GoogleWebAccountAlignmentRecorder {
 public:
  GoogleWebAccountAlignmentRecorder(PrefService& pref_service,
                                    IdentityManager& identity_manager);

  GoogleWebAccountAlignmentRecorder(const GoogleWebAccountAlignmentRecorder&) =
      delete;
  GoogleWebAccountAlignmentRecorder& operator=(
      const GoogleWebAccountAlignmentRecorder&) = delete;

  ~GoogleWebAccountAlignmentRecorder();

  static void RegisterProfilePrefs(PrefRegistrySimple* registry);

  void RecordUrlInteraction(const GURL& url);

  int GetActiveDaysLast28Days(const GaiaId& gaia_id) const;

  int GetUnparameterizedNonSearchActiveDaysLast28Days() const;

 private:
  int GetActiveDaysLast28Days(const GaiaId& gaia_id, base::Time now) const;
  int GetUnparameterizedNonSearchActiveDaysLast28Days(base::Time now) const;
  void RecordAccountActiveDay(const GaiaId& gaia_id, base::Time now);
  void RecordUnparameterizedActiveDay(base::Time now);

  const raw_ref<PrefService> pref_service_;
  SigninPrefs signin_prefs_;
  const raw_ref<IdentityManager> identity_manager_;
};

}  // namespace signin

#endif  // COMPONENTS_SIGNIN_CORE_BROWSER_GOOGLE_WEB_ACCOUNT_ALIGNMENT_RECORDER_H_
