---
name: webapps/no-sync-preferred-apps-change-in-observer
description: >-
  Check WebAppPublisherHelper App Service observers and publishing. Defer
  preferred-apps changes via PostTask and publish apps before setting supported
  links.
rubric: correctness
severity: blocking
---

<!-- Rationale: https://crbug.com/596092361#comment12 -->

**Rule.** In `chrome/browser/web_applications/app_service/`
(`WebAppPublisherHelper`), never mutate `PreferredAppsList` synchronously inside
an `apps::PreferredAppsListHandle::Observer` callback such as
`OnPreferredAppsListInitialized()` or `OnPreferredAppChanged()`. Defer mutations
such as `MaybeMigrateLinkCapturingPreferences()`,
`SetSupportedLinksPreference()`, or `RemoveSupportedLinksPreference()` via
`base::SequencedTaskRunner::GetCurrentDefault()->PostTask()`. Always call
`delegate_->PublishWebApp(...)` before calling
`MaybeSetSupportedLinksPreference(...)` or
`proxy->SetSupportedLinksPreference()`.

**Why.** `OnPreferredAppsListInitialized()` runs inside
`PreferredAppsList::Init()` before `PreferredAppsImpl::ReadCompleted()` flushes
`pending_preferred_apps_tasks_`, so synchronous writes apply ahead of queued
startup changes. Synchronous mutations inside `OnPreferredAppChanged()`
invalidate `PreferredAppsList::Init()` iteration and re-enter observer
notifications. Setting supported links before `PublishWebApp()` fails to attach
intent filters to the published `apps::AppPtr`.

## Examples

Bad:

```cpp
void WebAppPublisherHelper::OnPreferredAppsListInitialized() {
  // Runs before PreferredAppsImpl::ReadCompleted() flushes pending tasks.
  MaybeMigrateLinkCapturingPreferences();
}

void WebAppPublisherHelper::OnWebAppInstalled(const webapps::AppId& app_id) {
  const WebApp* web_app = GetWebApp(app_id);
  auto app = CreateWebApp(web_app);
  MaybeSetSupportedLinksPreference(web_app, /*app_had_supported_links=*/false);
  delegate_->PublishWebApp(std::move(app));
}
```

Good:

```cpp
void WebAppPublisherHelper::OnPreferredAppsListInitialized() {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &WebAppPublisherHelper::MaybeMigrateLinkCapturingPreferences,
          weak_ptr_factory_.GetWeakPtr()));
}

void WebAppPublisherHelper::OnWebAppInstalled(const webapps::AppId& app_id) {
  const WebApp* web_app = GetWebApp(app_id);
  auto app = CreateWebApp(web_app);
#if BUILDFLAG(IS_CHROMEOS)
  auto* proxy = apps::AppServiceProxyFactory::GetForProfile(profile_);
  bool app_had_supported_links = AppHasSupportedLinks(proxy, app_id);
#endif
  delegate_->PublishWebApp(std::move(app));
#if BUILDFLAG(IS_CHROMEOS)
  MaybeSetSupportedLinksPreference(web_app, app_had_supported_links);
#endif
}
```
