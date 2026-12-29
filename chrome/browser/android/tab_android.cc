// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/tab_android.h"

#include <stddef.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "base/check_is_test.h"
#include "base/functional/callback.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/user_metrics.h"
#include "base/notimplemented.h"
#include "base/scoped_observation.h"
#include "base/trace_event/trace_event.h"
#include "cc/slim/layer.h"
#include "chrome/browser/android/background_tab_manager.h"
#include "chrome/browser/android/chrome_window_color_provider_delegate.h"
#include "chrome/browser/android/compositor/tab_content_manager.h"
#include "chrome/browser/android/media/media_capture_devices_dispatcher_android.h"
#include "chrome/browser/android/selection/chrome_selection_dropdown_menu_delegate.h"
#include "chrome/browser/android/tab_features.h"
#include "chrome/browser/android/tab_web_contents_delegate_android.h"
#include "chrome/browser/android/tab_web_contents_destroyer.h"
#include "chrome/browser/android/web_contents_theme_client.h"
#include "chrome/browser/browser_about_handler.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/glic/browser_ui/glic_tab_indicator_helper.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/notifications/notification_permission_context.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/renderer_preferences_util.h"
#include "chrome/browser/resource_coordinator/tab_helper.h"
#include "chrome/browser/resource_coordinator/tab_load_tracker.h"
#include "chrome/browser/sync/glue/synced_tab_delegate_android.h"
#include "chrome/browser/tab/web_contents_state.h"
#include "chrome/browser/tab_contents/tab_util.h"
#include "chrome/browser/ui/android/context_menu_helper.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/startup/bad_flags_prompt.h"
#include "chrome/browser/ui/tabs/alert/tab_alert_controller.h"
#include "components/android_autofill/browser/android_autofill_client.h"
#include "components/android_autofill/browser/android_autofill_manager.h"
#include "components/android_autofill/browser/android_autofill_provider.h"
#include "components/android_autofill/browser/autofill_provider.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/content/browser/content_autofill_driver.h"
#include "components/infobars/content/content_infobar_manager.h"
#include "components/no_state_prefetch/browser/no_state_prefetch_manager.h"
#include "components/performance_manager/public/resource_attribution/page_context.h"
#include "components/performance_manager/public/resource_attribution/queries.h"
#include "components/performance_manager/public/resource_attribution/resource_types.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/split_tabs/android/split_tab_id_jni_conversion.h"
#include "components/tab_groups/android/tab_group_id_jni_conversion.h"  // IWYU pragma: keep
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/async_web_contents_destroyer_data.h"
#include "components/tabs/public/split_tab_collection.h"
#include "components/tabs/public/supports_handles.h"
#include "components/tabs/public/tab_alert.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_group_tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "third_party/blink/public/common/renderer_preferences/renderer_preferences.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/view_android.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/TabImpl_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

using chrome::android::BackgroundTabManager;

using content::GlobalRequestID;
using content::NavigationController;
using content::WebContents;

namespace {

struct LaunchTypeAtCreationForTesting : public base::SupportsUserData::Data {
  explicit LaunchTypeAtCreationForTesting(int value) : value(value) {}
  int value;
};

const void* const kLaunchTypeAtCreationForTestingKey =
    &kLaunchTypeAtCreationForTestingKey;

BrowserWindowInterface* FindBrowserWindowInterface(SessionID window_id) {
  if (!window_id.is_valid()) {
    return nullptr;
  }
  return GlobalBrowserCollection::GetInstance()->FindBrowserWithID(window_id);
}

ScopedJavaLocalRef<JTabImpl> GetJavaTabImpl(JNIEnv* env,
                                            const TabAndroid* tab) {
  return TabImplJni::getJavaObject(env, reinterpret_cast<intptr_t>(tab));
}

}  // namespace

// static
const TabAndroid* TabAndroid::FromWebContents(
    const content::WebContents* web_contents) {
  const tabs::TabLookupFromWebContents* helper =
      tabs::TabLookupFromWebContents::FromWebContents(web_contents);
  return helper ? static_cast<const TabAndroid*>(helper->model()) : nullptr;
}

// static
TabAndroid* TabAndroid::FromWebContents(content::WebContents* web_contents) {
  tabs::TabLookupFromWebContents* helper =
      tabs::TabLookupFromWebContents::FromWebContents(web_contents);
  return helper ? static_cast<TabAndroid*>(helper->model()) : nullptr;
}

// static
bool TabAndroid::IsWebContentsClosing(content::WebContents* web_contents) {
  if (!web_contents) {
    return false;
  }
  content::WebContents* outermost = web_contents->GetOutermostWebContents();
  if (web_contents->IsBeingDestroyed() || outermost->IsBeingDestroyed() ||
      tabs::AsyncWebContentsDestroyerData::WillBeDestroyed(outermost)) {
    return true;
  }
  TabAndroid* tab = TabAndroid::FromWebContents(outermost);
  return tab && (tab->IsClosing() || tab->IsDestroyed());
}

// static
TabAndroid* TabAndroid::FromTabInterface(tabs::TabInterface* tab_interface) {
  return static_cast<TabAndroid*>(tab_interface);
}

// static
const TabAndroid* TabAndroid::FromTabInterface(
    const tabs::TabInterface* tab_interface) {
  return static_cast<const TabAndroid*>(tab_interface);
}

// static
TabAndroid* TabAndroid::FromTabHandle(tabs::TabHandle handle) {
  return FromTabInterface(handle.Get());
}

// static
TabAndroid* TabAndroid::GetNativeTab(JNIEnv* env, JavaRef<JTab> obj) {
  // `TabAndroid` is always backed by a `TabImpl`; `tab_android.h` takes `JTab`
  // to avoid exposing `chrome_jni_headers`.
  return reinterpret_cast<TabAndroid*>(obj.As<JTabImpl>()->getNativePtr(env));
}

TabAndroid::TabAndroid(JNIEnv* env,
                       JavaRef<JTab> obj,
                       Profile* profile,
                       int tab_id)
    : tab_id_(tab_id),
      session_window_id_(SessionID::InvalidValue()),
      profile_(profile->GetWeakPtr()) {
  // `TabAndroid` is always backed by a `TabImpl`.
  obj.As<JTabImpl>()->setNativePtr(env, reinterpret_cast<intptr_t>(this));
}

TabAndroid::~TabAndroid() {
  CHECK(!parent_collection_)
      << "TabAndroid destroyed while still in a TabCollection!";
  JNIEnv* env = AttachCurrentThread();
  if (content_layer_) {
    content_layer_->RemoveAllChildren();
  }
  jni_zero::ScopedJavaLocalRef<JTabImpl> obj = GetJavaTabImpl(env, this);
  if (obj) {
    obj->clearNativePtr(env);
  }
}

// static
std::unique_ptr<TabAndroid> TabAndroid::CreateForTesting(
    Profile* profile,
    int tab_id,
    std::unique_ptr<content::WebContents> web_contents,
    std::optional<int> launch_type_at_creation) {
  if (web_contents) {
    night_mode::WebContentsThemeClient::CreateForWebContents(
        web_contents.get());
  }
  auto tab = base::WrapUnique(new TabAndroid(profile, tab_id));
  tab->web_contents_ = std::move(web_contents);
  if (launch_type_at_creation.has_value()) {
    tab->SetUserData(kLaunchTypeAtCreationForTestingKey,
                     std::make_unique<LaunchTypeAtCreationForTesting>(
                         *launch_type_at_creation));
  }
  if (tab->web_contents_) {
    tabs::TabLookupFromWebContents::CreateForWebContents(
        tab->web_contents_.get(), tab.get());
  }
  return tab;
}

SessionID TabAndroid::GetWindowId() const {
  return session_window_id_;
}

int TabAndroid::GetAndroidId() const {
  return tab_id_;
}

std::unique_ptr<WebContentsStateByteBuffer>
TabAndroid::GetWebContentsByteBuffer() const {
  JNIEnv* env = AttachCurrentThread();
  auto tab = GetJavaTabImpl(env, this);
  if (!tab) {
    return nullptr;
  }

  ScopedJavaLocalRef<JByteBuffer> state =
      tab->getWebContentsStateByteBuffer(env);
  if (!state) {
    return nullptr;
  }

  int version = tab->getWebContentsStateSavedStateVersion(env);

  // If the web contents is null (denoted by saved_state_version being
  // WebContentsState::kInvalidBufferVersion), return a nullptr.
  if (version == WebContentsState::kInvalidBufferVersion) {
    return nullptr;
  }

  return std::make_unique<WebContentsStateByteBuffer>(state, version);
}

ScopedJavaLocalRef<JTab> TabAndroid::GetJavaObject() {
  return GetJavaObject(AttachCurrentThread());
}

ScopedJavaLocalRef<JTab> TabAndroid::GetJavaObject() const {
  return GetJavaObject(AttachCurrentThread());
}

scoped_refptr<cc::slim::Layer> TabAndroid::GetContentLayer() {
  if (!content_layer_) {
    content_layer_ = cc::slim::Layer::Create();
    if (web_contents_) {
      content_layer_->InsertChild(web_contents_->GetNativeView()->GetLayer(),
                                  0);
    }
  }
  return content_layer_;
}

int TabAndroid::GetLaunchType() const {
  JNIEnv* env = AttachCurrentThread();
  return GetJavaTabImpl(env, this)->getLaunchType(env);
}

int TabAndroid::GetUserAgent() const {
  JNIEnv* env = AttachCurrentThread();
  return GetJavaTabImpl(env, this)->getUserAgent(env);
}

content::NavigationController::UserAgentOverrideOption
TabAndroid::CalculateUserAgentOverrideOption(const GURL& url) const {
  JNIEnv* env = AttachCurrentThread();
  auto j_obj = GetJavaTabImpl(env, this);
  if (!j_obj) {
    return content::NavigationController::UA_OVERRIDE_INHERIT;
  }
  return j_obj->calculateUserAgentOverrideOption(env, url);
}

bool TabAndroid::IsNativePage() const {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabImpl> j_obj = GetJavaTabImpl(env, this);
  if (!j_obj) {
    CHECK_IS_TEST();
    return false;
  }
  return j_obj->isNativePage(env);
}

bool TabAndroid::IsPdf() const {
  JNIEnv* env = AttachCurrentThread();
  return GetJavaTabImpl(env, this)->isPdf(env);
}

std::string TabAndroid::GetCanonicalFilepath() const {
  JNIEnv* env = AttachCurrentThread();
  return GetJavaTabImpl(env, this)->getCanonicalFilepath(env);
}

void TabAndroid::SetPdfNativePageForTesting(const std::string& url,
                                            const std::string& filepath) {
  JNIEnv* env = AttachCurrentThread();
  GetJavaTabImpl(env, this)->setPdfNativePageForTesting(  // IN-TEST
      env, url, filepath);
}

bool TabAndroid::IsUserInteractable() const {
  JNIEnv* env = AttachCurrentThread();
  auto j_obj = GetJavaTabImpl(env, this);
  if (!j_obj) {
    return false;
  }
  return j_obj->isUserInteractable(env);
}

bool TabAndroid::IsOffscreenRendering() const {
  JNIEnv* env = AttachCurrentThread();
  return GetJavaTabImpl(env, this)->isOffscreenRendering(env);
}

sync_sessions::SyncedTabDelegate* TabAndroid::GetSyncedTabDelegate() {
  if (!synced_tab_delegate_) {
    synced_tab_delegate_ = std::make_unique<SyncedTabDelegateAndroid>(this);
    if (web_contents_) {
      synced_tab_delegate_->SetWebContents(
          web_contents_.get(),
          tab_features_ ? tab_features_->task_tab_helper() : nullptr,
          tab_features_ ? tab_features_->supervised_user_navigation_observer()
                        : nullptr);
    }
  }
  return synced_tab_delegate_.get();
}

bool TabAndroid::IsIncognito() const {
  if (Profile* p = profile()) {
    return p->IsOffTheRecord();
  }
  JNIEnv* env = AttachCurrentThread();
  return GetJavaTabImpl(env, this)->isIncognito(env);
}

base::Time TabAndroid::GetLastShownTimestamp() const {
  JNIEnv* env = AttachCurrentThread();
  const int64_t timestamp =
      GetJavaTabImpl(env, this)->getLastShownTimestamp(env);
  return (timestamp == -1)
             ? base::Time()
             : base::Time::FromMillisecondsSinceUnixEpoch(timestamp);
}

int TabAndroid::GetTabLaunchTypeAtCreation() const {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabImpl> j_tab = GetJavaTabImpl(env, this);
  if (!j_tab) {
    CHECK_IS_TEST();
    if (const auto* data = static_cast<const LaunchTypeAtCreationForTesting*>(
            GetUserData(kLaunchTypeAtCreationForTestingKey))) {
      return data->value;
    }
    return static_cast<int>(TabModel::TabLaunchType::UNSET);
  }
  return j_tab->getTabLaunchTypeAtCreation(env);
}

int TabAndroid::GetParentId() const {
  JNIEnv* env = AttachCurrentThread();
  return GetJavaTabImpl(env, this)->getParentId(env);
}

void TabAndroid::DeleteFrozenNavigationEntries(
    const WebContentsState::DeletionPredicate& predicate) {
  JNIEnv* env = AttachCurrentThread();
  GetJavaTabImpl(env, this)->deleteNavigationEntriesFromFrozenState(
      env, reinterpret_cast<intptr_t>(&predicate));
}

void TabAndroid::SetWindowSessionID(SessionID window_id) {
  session_window_id_ = window_id;

  if (!web_contents()) {
    return;
  }

  sessions::SessionTabHelper* session_tab_helper =
      sessions::SessionTabHelper::FromWebContents(web_contents());
  session_tab_helper->SetWindowID(session_window_id_);
}

bool TabAndroid::IsClosing() const {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabImpl> j_obj = GetJavaTabImpl(env, this);
  if (!j_obj) {
    CHECK_IS_TEST();
    return false;
  }
  return j_obj->isClosing(env);
}

bool TabAndroid::IsDestroyed() const {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabImpl> j_obj = GetJavaTabImpl(env, this);
  if (!j_obj) {
    CHECK_IS_TEST();
    return false;
  }
  return j_obj->isDestroyed(env);
}

bool TabAndroid::IsCustomTab() const {
  JNIEnv* env = AttachCurrentThread();
  return GetJavaTabImpl(env, this)->isCustomTab(env);
}

bool TabAndroid::IsHidden() const {
  JNIEnv* env = AttachCurrentThread();
  return GetJavaTabImpl(env, this)->isHidden(env);
}

void TabAndroid::SetMediaState(int media_state) {
  JNIEnv* env = AttachCurrentThread();
  GetJavaTabImpl(env, this)->setMediaState(env, media_state);
}

void TabAndroid::DeleteSelf() {
  // No-op: Java TabImpl owns the lifetime of TabAndroid.
}

void TabAndroid::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void TabAndroid::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void TabAndroid::Destroy() {
  delete this;
}

void TabAndroid::AttachWebContentsToContentLayer(
    content::WebContents* web_contents) {
  CHECK(web_contents);
  GetContentLayer()->InsertChild(web_contents->GetNativeView()->GetLayer(), 0);
}

bool TabAndroid::HasParentCollection() {
  return parent_collection_ != nullptr;
}

void TabAndroid::InitWebContents(
    JNIEnv* env,
    bool incognito,
    bool is_background_tab,
    content::WebContents* web_contents,
    JavaRef<JTabWebContentsDelegateAndroidImpl> jweb_contents_delegate,
    JavaRef<JContextMenuPopulatorFactory> jcontext_menu_populator_factory) {
  web_contents_.reset(web_contents);
  CHECK(web_contents_.get(), base::NotFatalUntil::M161);

  night_mode::WebContentsThemeClient::CreateForWebContents(web_contents_.get());

  if (!base::FeatureList::IsEnabled(
          chrome::android::kClankStartupTabOptimizations)) {
    renderer_preferences_util::UpdateFromSystemSettings(
        web_contents_->GetMutableRendererPrefs(),
        Profile::FromBrowserContext(web_contents_->GetBrowserContext()));
  }
  web_contents_->SetOwnerLocationForDebug(FROM_HERE);

  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents_.get(),
                                                       this);
  ChromeWindowColorProviderDelegate::InitWebContentsColorProviderSource(
      web_contents_.get());
  web_contents_delegate_ =
      std::make_unique<android::TabWebContentsDelegateAndroid>(
          env, jweb_contents_delegate, web_contents_.get());
  web_contents_->SetDelegate(web_contents_delegate_.get());
  web_contents_->SetSelectionPopupDelegate(
      std::make_unique<android::ChromeSelectionDropdownMenuDelegate>());

  tab_features_ =
      std::make_unique<tabs::TabFeatures>(web_contents_.get(), profile());
  // When restoring a frame that was unloaded we re-create the TabAndroid and
  // its host. This triggers visibility changes in both the Browser and
  // Renderer. We need to start tracking the content-to-visible time now. On
  // Android the tab controller does not send a visibility change until later
  // on, at which point it is too late to attempt to track tab changes for
  // unloaded frames. If the tab is created in the background, its visibility
  // will be HIDDEN and the tab switch start time will be recorded when it's
  // made visible in OnShow.
  if (web_contents_->GetVisibility() != content::Visibility::HIDDEN) {
    web_contents_->SetTabSwitchStartTime(
        base::TimeTicks::Now(),
        resource_coordinator::ResourceCoordinatorTabHelper::IsLoaded(
            web_contents_.get()),
        /*had_saved_frame_at_start=*/false,
        resource_coordinator::ResourceCoordinatorTabHelper::IsFrozen(
            web_contents_.get()));
  }

  const SessionID session_id =
      sessions::SessionTabHelper::IdForTab(web_contents_.get());
  CHECK(session_id.is_valid());
  SetSessionId(session_id.id());
  SetWindowSessionID(session_window_id_);

  ContextMenuHelper::FromWebContents(web_contents_.get())
      ->SetPopulatorFactory(jcontext_menu_populator_factory);

  if (synced_tab_delegate_) {
    synced_tab_delegate_->SetWebContents(
        web_contents_.get(), tab_features_->task_tab_helper(),
        tab_features_->supervised_user_navigation_observer());
  }

  // Verify that the WebContents this tab represents matches the expected
  // off the record state.
  CHECK_EQ(profile()->IsOffTheRecord(), incognito);

  if (is_background_tab) {
    BackgroundTabManager::CreateForWebContents(web_contents_.get(), profile());
  }
  if (content_layer_) {
    content_layer_->InsertChild(web_contents_->GetNativeView()->GetLayer(), 0);
  }

  // Shows a warning notification for dangerous flags in about:flags.
  ShowBadFlagsPrompt(web_contents_.get());

  if (glic::GlicEnabling::IsProfileEligible(profile())) {
    glic_tab_indicator_helper_ =
        std::make_unique<glic::GlicTabIndicatorHelper>(this);
  }
  tab_alert_controller_ = std::make_unique<tabs::TabAlertController>(*this);
  alert_to_show_subscription_ =
      tab_alert_controller_->AddAlertToShowChangedCallback(base::BindRepeating(
          &TabAndroid::OnAlertStateChanged, base::Unretained(this)));
  std::optional<tabs::TabAlert> initial_alert =
      tab_alert_controller_->GetAlertToShow();
  if (initial_alert.has_value() ||
      !base::FeatureList::IsEnabled(
          chrome::android::kClankStartupTabOptimizations)) {
    OnAlertStateChanged(initial_alert);
  }

  for (Observer& observer : observers_) {
    observer.OnInitWebContents(this);
  }
}

void TabAndroid::OnAlertStateChanged(
    std::optional<tabs::TabAlert> alert_state) {
  JNIEnv* env = AttachCurrentThread();
  int32_t alert_val =
      std::to_underlying(alert_state.value_or(tabs::TabAlert::kNone));
  GetJavaTabImpl(env, this)->onAlertStateChanged(env, alert_val);
}

void TabAndroid::GetMemoryUsageBytes(
    base::OnceCallback<void(int64_t)> callback) {
  if (!web_contents_) {
    std::move(callback).Run(0);
    return;
  }

  std::optional<resource_attribution::PageContext> page_context =
      resource_attribution::PageContext::FromWebContents(web_contents_.get());

  if (!page_context.has_value()) {
    std::move(callback).Run(0);
    return;
  }

  resource_attribution::QueryBuilder()
      .AddResourceType(resource_attribution::ResourceType::kMemorySummary)
      .AddResourceContext(page_context.value())
      .QueryOnce(base::BindOnce(
          [](base::OnceCallback<void(int64_t)> callback,
             const resource_attribution::QueryResultMap& results) {
            int64_t bytes_used = 0;
            for (const auto& [context, result] : results) {
              if (result.memory_summary_result.has_value()) {
                bytes_used =
                    result.memory_summary_result->private_footprint.InBytes();
                break;
              }
            }
            std::move(callback).Run(bytes_used);
          },
          std::move(callback)));
}

void TabAndroid::InitializeAutofillIfNecessary() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  CHECK(autofill::AutofillProvider::FromWebContents(web_contents_.get()),
        base::NotFatalUntil::M161);
  if (autofill::ContentAutofillClient::FromWebContents(web_contents_.get())) {
    // We need to initialize the keyboard suppressor before creating any
    // AutofillManagers and after the autofill client is available.
    autofill::AutofillProvider::FromWebContents(web_contents_.get())
        ->MaybeInitKeyboardSuppressor();
    return;
  }
  android_autofill::AndroidAutofillClient::CreateForWebContents(
      web_contents_.get());

  // We need to initialize the keyboard suppressor before creating any
  // AutofillManagers and after the autofill client is available.
  autofill::AutofillProvider::FromWebContents(web_contents_.get())
      ->MaybeInitKeyboardSuppressor();

  autofill::ContentAutofillDriver::GetForRenderFrameHost(
      web_contents_->GetPrimaryMainFrame());
}

void TabAndroid::UpdateDelegates(
    JNIEnv* env,
    JavaRef<JTabWebContentsDelegateAndroidImpl> jweb_contents_delegate,
    JavaRef<JContextMenuPopulatorFactory> jcontext_menu_populator_factory) {
  ContextMenuHelper::FromWebContents(web_contents())
      ->SetPopulatorFactory(jcontext_menu_populator_factory);
  web_contents_delegate_ =
      std::make_unique<android::TabWebContentsDelegateAndroid>(
          env, jweb_contents_delegate, web_contents());
  web_contents()->SetDelegate(web_contents_delegate_.get());
}

void TabAndroid::UpdateColorProviderSource() {
  ChromeWindowColorProviderDelegate::UpdateWebContentsColorProviderSource(
      web_contents_.get(),
      web_contents_ ? web_contents_->GetTopLevelNativeWindow() : nullptr);
}

void TabAndroid::SendDidActivateUpdate() {
  did_activate_callback_list_.Notify(this);
}

void TabAndroid::SendWillDeactivateUpdate() {
  will_deactivate_callback_list_.Notify(this);
}

void TabAndroid::SendDidBecomeVisibleUpdate() {
  did_become_visible_callback_list_.Notify(this);
}

void TabAndroid::SendWillBecomeHiddenUpdate() {
  will_become_hidden_callback_list_.Notify(this);
}

void TabAndroid::SendDidInsertUpdate() {
  did_insert_callback_list_.Notify(this);
}

void TabAndroid::SendWillDetachUpdate(int32_t detach_reason) {
  will_detach_callback_list_.Notify(
      this, static_cast<tabs::TabInterface::DetachReason>(detach_reason));
}

namespace {
void WillRemoveWebContentsFromTab(content::WebContents* contents,
                                  bool clear_delegate) {
  if (!contents) {
    return;
  }

  contents->GetNativeView()->GetLayer()->RemoveFromParent();

  if (clear_delegate) {
    // A beforeunload auto-close suppression mark belongs to a closure of the
    // tab this WebContents is leaving, and the delegate being detached here is
    // the only thing that consumes one. Dropping it keeps it from being spent
    // on a later closure under a different delegate. A completion arriving
    // while there is no delegate closes nothing either way.
    android::TabWebContentsDelegateAndroid::SetSuppressBeforeUnloadAutoClose(
        contents, /*suppress=*/false);
    contents->SetDelegate(nullptr);
  }
}

}  // namespace

void TabAndroid::ResetTabAlertController() {
  glic_tab_indicator_helper_.reset();
  alert_to_show_subscription_ = {};
  if (tab_alert_controller_ &&
      tab_alert_controller_->GetAlertToShow().has_value()) {
    OnAlertStateChanged(std::nullopt);
  }
  tab_alert_controller_.reset();
}

tabs::TabDestroyStatus TabAndroid::DestroyWebContents() {
  WillRemoveWebContentsFromTab(web_contents(), /*clear_delegate=*/false);

  content::RenderProcessHost* process =
      web_contents() ? web_contents()->GetPrimaryMainFrame()->GetProcess()
                     : nullptr;
  bool fast_shutdown_succeeded =
      process && process->FastShutdownIfPossible(1, false);

  if (!fast_shutdown_succeeded && web_contents() &&
      !web_contents()->GetBrowserContext()->ShutdownStarted()) {
    return DestroyWebContentsSlowShutdown();
  }

  media_capture_devices_dispatcher_android::NotifyStopped(web_contents());
  ResetTabAlertController();
  if (synced_tab_delegate_) {
    synced_tab_delegate_->ResetWebContents();
  }
  tab_features_.reset();
  web_contents_.reset();
  content_layer_.reset();

  return tabs::TabDestroyStatus::FAST_SHUTDOWN;
}

tabs::TabDestroyStatus TabAndroid::DestroyWebContentsSlowShutdown() {
  tabs::AsyncWebContentsDestroyerData::CreateForWebContents(
      web_contents_.get());
  std::unique_ptr<content::WebContents> contents =
      ReleaseWebContentsInternal(/*keep_session_id=*/true,
                                 /*clear_delegate=*/true);
  tabs::TabWebContentsDestroyer::DestroyWebContents(std::move(contents));
  return tabs::TabDestroyStatus::SLOW_SHUTDOWN;
}

void TabAndroid::ReleaseWebContents() {
  ReleaseWebContentsInternal(/*keep_session_id=*/false,
                             /*clear_delegate=*/true)
      .release();
}

std::unique_ptr<content::WebContents>
TabAndroid::ReleaseWebContentsForTesting() {
  return ReleaseWebContentsInternal(/*keep_session_id=*/false,
                                    /*clear_delegate=*/true);
}

std::unique_ptr<content::WebContents> TabAndroid::ReleaseWebContentsInternal(
    bool keep_session_id,
    bool clear_delegate) {
  WillRemoveWebContentsFromTab(web_contents(), clear_delegate);

  ResetTabAlertController();
  if (synced_tab_delegate_) {
    synced_tab_delegate_->ResetWebContents();
  }
  tab_features_.reset();
  std::unique_ptr<content::WebContents> released_contents =
      std::move(web_contents_);
  if (released_contents) {
    released_contents->SetOwnerLocationForDebug(std::nullopt);
    released_contents->RemoveUserData(
        tabs::TabLookupFromWebContents::UserDataKey());
    ChromeWindowColorProviderDelegate::UpdateWebContentsColorProviderSource(
        released_contents.get(), /*window=*/nullptr);
  }

  if (!keep_session_id) {
    ClearSessionId();
  }

  content_layer_.reset();
  return released_contents;
}

// static
std::unique_ptr<content::WebContents> TabAndroid::TakeWebContentsAndDestroyTab(
    TabAndroid* tab,
    base::PassKey<TabModelJniBridge>) {
  CHECK(tab, base::NotFatalUntil::M161);
  content::WebContents* raw_contents = tab->web_contents();
  JNIEnv* env = AttachCurrentThread();
  // WARNING: This call synchronously deletes `tab`. Do not access `tab` after
  // this line.
  GetJavaTabImpl(env, tab)->destroyInternal(env,
                                            /*deleteNativeWebContents=*/false);

  // Wrap and return the WebContents as a unique_ptr.
  return base::WrapUnique(raw_contents);
}

bool TabAndroid::IsPhysicalBackingSizeEmpty(
    content::WebContents* web_contents) {
  auto size = web_contents->GetNativeView()->GetPhysicalBackingSize();
  return size.IsEmpty();
}

void TabAndroid::OnPhysicalBackingSizeChanged(
    content::WebContents* web_contents,
    int32_t width,
    int32_t height) {
  gfx::Size size(width, height);
  web_contents->GetNativeView()->OnPhysicalBackingSizeChanged(size);
}

void TabAndroid::SetActiveNavigationEntryTitleForUrl(const std::string& url,
                                                     std::u16string title) {
  CHECK(web_contents(), base::NotFatalUntil::M161);

  content::NavigationEntry* entry =
      web_contents()->GetController().GetVisibleEntry();
  // Some native pages are shown for an entry whose virtual URL differs from the
  // native page URL, e.g. a PdfPage for a web PDF has the internal
  // chrome-native://pdf URL, while the virtual URL is the PDF URL. Accept a
  // match against either URL.
  if (entry &&
      (url == entry->GetVirtualURL().spec() || url == entry->GetURL().spec())) {
    entry->SetTitle(std::move(title));
  }
}

void TabAndroid::OnShow() {
  // When changing tabs to one that is unloaded, the tab change notification
  // arrives before the request to InitWebContents. In that case do nothing and
  // allow initialization to record timing.
  //
  // Similarly if we are already visible do not enqueue a timing request.
  if (!web_contents_ ||
      web_contents_->GetVisibility() != content::Visibility::HIDDEN) {
    return;
  }

  // TODO(crbug.com/40868330): When a tab is backgrounded, and then brought
  // again to the foreground it's TabLoadTracker state gets stuck in LOADING.
  // This disagrees with the WebContents internal state. So for now we can only
  // trust UNLOADED. TabLoadTracker::DidStopLoading is not being called
  // correctly except for the initial load in InitWebContents.
  bool loaded =
      resource_coordinator::TabLoadTracker::Get()->GetLoadingState(
          web_contents_.get()) != mojom::LifecycleUnitLoadingState::UNLOADED &&
      !web_contents_->IsLoading();
  const content::RenderWidgetHostView* view =
      web_contents_->GetRenderWidgetHostView();
  web_contents_->SetTabSwitchStartTime(
      base::TimeTicks::Now(), loaded, view && view->HasSavedCompositorFrame(),
      resource_coordinator::ResourceCoordinatorTabHelper::IsFrozen(
          web_contents_.get()));
}

void TabAndroid::NotifyPinnedStateChanged(bool is_pinned) {
  pinned_state_changed_callback_list_.Notify(this, is_pinned);
}

void TabAndroid::NotifyTabGroupChanged(
    std::optional<tab_groups::TabGroupId> tab_group_id) {
  group_changed_callback_list_.Notify(this, tab_group_id);
}

void TabAndroid::NotifySplitTabChanged(
    std::optional<split_tabs::SplitTabId> split_tab_id) {
  split_changed_callback_list_.Notify(this, split_tab_id);
}

bool TabAndroid::IsDragging() const {
  JNIEnv* env = AttachCurrentThread();
  return GetJavaTabImpl(env, this)->isDragging(env);
}

void TabAndroid::OnDraggingStateChanged(bool is_dragging) {
  dragging_changed_callback_list_.Notify(this, is_dragging);
}

base::CallbackListSubscription TabAndroid::RegisterDraggingChanged(
    DraggingChangedCallback callback) {
  return dragging_changed_callback_list_.Add(std::move(callback));
}

scoped_refptr<content::DevToolsAgentHost> TabAndroid::GetDevToolsAgentHost() {
  return devtools_host_;
}

void TabAndroid::SetDevToolsAgentHost(
    scoped_refptr<content::DevToolsAgentHost> host) {
  devtools_host_ = std::move(host);
}

bool TabAndroid::IsTrustedWebActivity() const {
  JNIEnv* env = AttachCurrentThread();
  auto obj = GetJavaTabImpl(env, this);
  if (!obj) {
    return false;
  }
  return obj->isTrustedWebActivity(env);
}

base::WeakPtr<TabAndroid> TabAndroid::GetTabAndroidWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

base::WeakPtr<tabs::TabInterface> TabAndroid::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

content::WebContents* TabAndroid::GetContents() const {
  return web_contents_.get();
}

void TabAndroid::LoadIfNeeded() {
  JNIEnv* env = AttachCurrentThread();
  // This ensures that screenshots of tabs that haven't been foregrounded at
  // least have an approximation of the correct size.
  bool force_backing_size = true;
  GetJavaTabImpl(env, this)->loadIfNeeded(env, force_backing_size);
}

std::u16string TabAndroid::GetTitle() const {
  JNIEnv* env = AttachCurrentThread();
  return GetJavaTabImpl(env, this)->getTitle(env);
}

GURL TabAndroid::GetURL() const {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabImpl> j_obj = GetJavaTabImpl(env, this);
  if (!j_obj) {
    CHECK_IS_TEST();
    return web_contents() ? web_contents()->GetVisibleURL() : GURL();
  }
  return j_obj->getUrl(env);
}

base::Time TabAndroid::GetLastActiveTime() const {
  if (web_contents()) {
    return web_contents()->GetLastActiveTime();
  }
  return GetLastShownTimestamp();
}

Profile* TabAndroid::GetProfile() const {
  return profile();
}

void TabAndroid::Close() {
  JNIEnv* env = AttachCurrentThread();
  TabImplJni::closeTabFromNative(env, GetJavaObject(env));
}

base::CallbackListSubscription TabAndroid::RegisterWillDiscardContents(
    WillDiscardContentsCallback callback) {
  // Discarding does not replace WebContents instances on Android.
  return base::CallbackListSubscription();
}

bool TabAndroid::IsActivated() const {
  JNIEnv* env = AttachCurrentThread();
  auto j_obj = GetJavaTabImpl(env, this);
  // May be null in C++ unit tests.
  if (!j_obj) {
    return false;
  }
  return j_obj->isActivated(env);
}

base::CallbackListSubscription TabAndroid::RegisterDidActivate(
    DidActivateCallback callback) {
  return did_activate_callback_list_.Add(std::move(callback));
}

base::CallbackListSubscription TabAndroid::RegisterWillDeactivate(
    WillDeactivateCallback callback) {
  return will_deactivate_callback_list_.Add(std::move(callback));
}

bool TabAndroid::IsVisible() const {
  return !IsHidden();
}

bool TabAndroid::IsSelected() const {
  JNIEnv* env = AttachCurrentThread();
  return GetJavaTabImpl(env, this)->isMultiSelected(env);
}

base::CallbackListSubscription TabAndroid::RegisterDidBecomeVisible(
    DidBecomeVisibleCallback callback) {
  return did_become_visible_callback_list_.Add(std::move(callback));
}

base::CallbackListSubscription TabAndroid::RegisterWillBecomeHidden(
    WillBecomeHiddenCallback callback) {
  return will_become_hidden_callback_list_.Add(std::move(callback));
}

base::CallbackListSubscription TabAndroid::RegisterWillDetach(
    WillDetach callback) {
  return will_detach_callback_list_.Add(std::move(callback));
}

base::CallbackListSubscription TabAndroid::RegisterDidInsert(
    DidInsertCallback callback) {
  return did_insert_callback_list_.Add(std::move(callback));
}

base::CallbackListSubscription TabAndroid::RegisterPinnedStateChanged(
    PinnedStateChangedCallback callback) {
  return pinned_state_changed_callback_list_.Add(std::move(callback));
}

base::CallbackListSubscription TabAndroid::RegisterGroupChanged(
    GroupChangedCallback callback) {
  return group_changed_callback_list_.Add(std::move(callback));
}

base::CallbackListSubscription TabAndroid::RegisterSplitChanged(
    SplitChangedCallback callback) {
  return split_changed_callback_list_.Add(std::move(callback));
}

base::CallbackListSubscription TabAndroid::RegisterBlockedStateChanged(
    BlockedStateChangedCallback callback) {
  NOTIMPLEMENTED();
  return base::CallbackListSubscription();
}

// For now tab scoped modals should continue to be handled by the window-scoped
// ModalDialogManager class in Java.
// TODO(crbug.com/422208977): Investigate adding a capability to trigger tab
// scoped modals directly to tab.

bool TabAndroid::CanShowModalUI() const {
  NOTIMPLEMENTED();
  return false;
}

std::unique_ptr<tabs::ScopedTabModalUI> TabAndroid::ShowModalUI() {
  NOTIMPLEMENTED();
  return nullptr;
}

base::CallbackListSubscription TabAndroid::RegisterModalUIChanged(
    TabInterfaceCallback callback) {
  NOTIMPLEMENTED();
  return base::CallbackListSubscription();
}

bool TabAndroid::IsInNormalWindow() const {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabImpl> j_tab = GetJavaTabImpl(env, this);
  if (!j_tab) {
    CHECK_IS_TEST();
    return false;
  }
  return j_tab->isTabInBrowser(env);
}

BrowserWindowInterface* TabAndroid::GetBrowserWindowInterface() {
  return FindBrowserWindowInterface(session_window_id_);
}

const BrowserWindowInterface* TabAndroid::GetBrowserWindowInterface() const {
  return FindBrowserWindowInterface(session_window_id_);
}

tabs::TabFeatures* TabAndroid::GetTabFeatures() {
  return tab_features_.get();
}

const tabs::TabFeatures* TabAndroid::GetTabFeatures() const {
  return tab_features_.get();
}

bool TabAndroid::IsPinned() const {
  JNIEnv* env = AttachCurrentThread();
  return GetJavaTabImpl(env, this)->getIsPinned(env);
}

// TODO(crbug.com/465427156): Investigate what is needed to implement this.
bool TabAndroid::IsBlocked() const {
  NOTIMPLEMENTED();
  return false;
}

bool TabAndroid::IsSplit() const {
  return GetSplit().has_value();
}

std::optional<tab_groups::TabGroupId> TabAndroid::GetGroup() const {
  JNIEnv* env = AttachCurrentThread();
  return GetJavaTabImpl(env, this)->getTabGroupId(env);
}

std::optional<split_tabs::SplitTabId> TabAndroid::GetSplit() const {
  JNIEnv* env = AttachCurrentThread();
  return GetJavaTabImpl(env, this)->getSplitTabId(env);
}

tabs::TabCollection* TabAndroid::GetParentCollection(
    base::PassKey<tabs::TabCollection>) const {
  return parent_collection_;
}

const tabs::TabCollection* TabAndroid::GetParentCollection() const {
  return parent_collection_;
}

void TabAndroid::OnReparented(tabs::TabCollection* parent,
                              base::PassKey<tabs::TabCollection> pass_key) {
  parent_collection_ = parent;
  OnAncestorChanged(pass_key);
}

void TabAndroid::OnAncestorChanged(base::PassKey<tabs::TabCollection>) {
  // Only update cached properties when attached to a root TabStripCollection.
  //
  // Skipping updates when a tab or an ancestor sub-collection (such as
  // SplitTabCollection or TabGroupTabCollection) is detached preserves pinned,
  // grouped, and/or split states across transient reparenting and undoable
  // closures.
  tabs::TabCollection* root = parent_collection_;
  while (root && root->GetParentCollection()) {
    root = root->GetParentCollection();
  }

  if (root && root->type() == tabs::TabCollection::Type::TABSTRIP) {
    UpdateProperties();
  }
}

ui::UnownedUserDataHost& TabAndroid::GetUnownedUserDataHost() {
  return unowned_user_data_host_;
}

const ui::UnownedUserDataHost& TabAndroid::GetUnownedUserDataHost() const {
  return unowned_user_data_host_;
}

TabAndroid::TabAndroid(Profile* profile, int tab_id)
    : tab_id_(tab_id),
      session_window_id_(SessionID::InvalidValue()),
      profile_(profile->GetWeakPtr()) {
  CHECK_IS_TEST();
}

void TabAndroid::UpdateProperties() {
  bool pinned = false;
  std::optional<tab_groups::TabGroupId> tab_group_id;
  std::optional<split_tabs::SplitTabId> split_tab_id;

  tabs::TabCollection* ancestor = parent_collection_;
  while (ancestor) {
    switch (ancestor->type()) {
      case tabs::TabCollection::Type::PINNED:
        pinned = true;
        break;
      case tabs::TabCollection::Type::GROUP:
        tab_group_id = static_cast<tabs::TabGroupTabCollection*>(ancestor)
                           ->GetTabGroupId();
        break;
      case tabs::TabCollection::Type::SPLIT:
        split_tab_id =
            static_cast<tabs::SplitTabCollection*>(ancestor)->GetSplitTabId();
        break;
      case tabs::TabCollection::Type::TABSTRIP:
      case tabs::TabCollection::Type::UNPINNED:
        break;
    }
    ancestor = ancestor->GetParentCollection();
  }

  JNIEnv* env = AttachCurrentThread();
  GetJavaTabImpl(env, this)->updateParentCollectionProperties(
      env, pinned, tab_group_id, split_tab_id);
}

ScopedJavaLocalRef<JTab> TabAndroid::GetJavaObject(JNIEnv* env) const {
  // `TabImpl` implements `Tab`; JNI mirror types have a flat hierarchy.
  return GetJavaTabImpl(env, this).As<JTab>();
}

static TabAndroid* JNI_TabImpl_FromWebContents(
    content::WebContents* web_contents) {
  return web_contents ? TabAndroid::FromWebContents(web_contents) : nullptr;
}

static bool JNI_TabImpl_HandleNonNavigationAboutURL(const GURL& url) {
  // TODO(crbug.com/418187845): Set browser context to support URL block policy.
  return HandleNonNavigationAboutURL(url, /*context=*/nullptr);
}

static void JNI_TabImpl_Init(JNIEnv* env,
                             JavaRef<JTabImpl> obj,
                             Profile* profile,
                             int32_t id) {
  TRACE_EVENT0("native", "TabAndroid::Init");
  // This will automatically bind to the Java object and pass ownership there.
  // Mirror types have a flat hierarchy, so convert TabImpl to its Tab
  // interface explicitly.
  new TabAndroid(env, obj.As<JTab>(), profile, id);
}

DEFINE_JNI(TabImpl)
