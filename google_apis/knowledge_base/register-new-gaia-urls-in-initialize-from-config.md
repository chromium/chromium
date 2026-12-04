---
name: google_apis/register-new-gaia-urls-in-initialize-from-config
description: "When adding or customizing Gaia and Google API endpoints, do not add individual command-line switches to gaia_switches."
rubric: design
severity: should_fix
---

**Rule.** When adding or customizing Gaia and Google API endpoints, do not add
individual command-line switches to `gaia_switches`. Instead, register defaults
in `GaiaUrls::InitializeDefault()` and configure overrides via `GaiaConfig` in
`GaiaUrls::InitializeFromConfig()` using
`config->GetURLIfExists(URL_KEY_AND_PTR(...))` (or `config->GetURLIfExists(key,
&url)`). In `gaia_urls_unittest.cc`, update `InitializeDefault_AllUrls`,
`InitializeFromConfig_AllUrls`, and `InitializeFromConfig_AllBaseUrls`, along
with their backing JSON fixtures (`google_apis/test/data/gaia/all_urls.json`,
and `all_base_urls.json` when adding a new base origin), to verify URL
resolution across default URLs, configuration overrides, and base URL overrides.

**Why.** GaiaConfig provides a unified, JSON-based configuration mechanism for
custom Gaia and Google API endpoints across test and sandbox environments,
preventing command-line switch sprawl in gaia_switches. Registering endpoints in
InitializeFromConfig() ensures configuration overrides take effect, while
updating GaiaUrlsTest suites verifies default and overridden resolution against
regressions.

## Examples

Bad:

```cpp
// In gaia_switches.h:
// BAD: Adding new command-line switches for custom endpoint URLs.
COMPONENT_EXPORT(GOOGLE_APIS) extern const char kGoogleApisMtlsUrl[];

// In gaia_urls.cc:
void GaiaUrls::InitializeFromConfig() {
  GaiaConfig* config = GaiaConfig::GetInstance();
  if (!config) return;
  config->GetURLIfExists(URL_KEY_AND_PTR(oauth2_token_url));
  // BAD: Newly added mtls_oauth2_token_url omitted from GaiaConfig overrides.
}

// In gaia_urls_unittest.cc:
// BAD: Omitting coverage for new URLs in InitializeDefault_AllUrls and InitializeFromConfig suites.
```

Good:

```cpp
// In gaia_urls.cc:
void GaiaUrls::InitializeFromConfig() {
  GaiaConfig* config = GaiaConfig::GetInstance();
  if (!config) return;
  config->GetURLIfExists(URL_KEY_AND_PTR(oauth2_token_url));
  // GOOD: Configure custom endpoints via GaiaConfig rather than new gaia_switches.
  config->GetURLIfExists(URL_KEY_AND_PTR(mtls_oauth2_token_url));
}

// In gaia_urls_unittest.cc:
TEST_F(GaiaUrlsTest, InitializeDefault_AllUrls) {
  // GOOD: Verify new endpoint URL in default and config test suites.
  EXPECT_EQ(gaia_urls()->mtls_oauth2_token_url().spec(),
            "https://oauth2.mtls.googleapis.com/token");
}
```
