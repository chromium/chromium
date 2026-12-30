// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SEARCH_ENGINES_GOOGLE_SEARCH_HOST_OVERRIDE_H_
#define CHROME_BROWSER_SEARCH_ENGINES_GOOGLE_SEARCH_HOST_OVERRIDE_H_

class GURL;
class Profile;

// Returns `url` with google_util::ApplyGoogleSearchHostOverride() applied if
// the default search engine of `profile` uses the Google search host override,
// or `url` unchanged otherwise. See
// TemplateURLService::DefaultSearchProviderUsesGoogleSearchHostOverride().
// Use this rather than google_util::ApplyGoogleSearchHostOverride(), so that
// pages load on the same host as the profile's Google Search pages.
// Off-the-record profiles follow their original profile.
//
// TODO(crbug.com/598274344): Remove this once the GoogleSearchHostOverride
// experiment concludes.
[[nodiscard]] GURL ApplyGoogleSearchHostOverrideForProfile(Profile& profile,
                                                           const GURL& url);

#endif  // CHROME_BROWSER_SEARCH_ENGINES_GOOGLE_SEARCH_HOST_OVERRIDE_H_
