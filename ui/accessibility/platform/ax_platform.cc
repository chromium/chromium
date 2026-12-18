// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/accessibility/platform/ax_platform.h"

#include "base/check_op.h"
#include "ui/accessibility/platform/ax_mode_observer.h"

#if BUILDFLAG(IS_WIN)
#include <oleacc.h>

#include <uiautomation.h>
#endif  // BUILDFLAG(IS_WIN)

namespace ui {

namespace {

AXPlatform* g_instance = nullptr;

}  // namespace

// static
AXPlatform& AXPlatform::GetInstance() {
  CHECK_NE(g_instance, nullptr)
      << "AXPlatform::GetInstance() called before AXPlatform was initialized "
         "or destroyed. If you are in a browser test, you may need cleanup in "
         "TearDownOnMainThread().";
  DCHECK_CALLED_ON_VALID_THREAD(g_instance->thread_checker_);
  return *g_instance;
}

AXPlatform::AXPlatform(Delegate& delegate) : delegate_(delegate) {
  CHECK_EQ(g_instance, nullptr, base::NotFatalUntil::M163);
  g_instance = this;
}

AXPlatform::~AXPlatform() {
  CHECK_EQ(g_instance, this, base::NotFatalUntil::M163);
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  g_instance = nullptr;
}

AXMode AXPlatform::GetMode() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  return delegate_->GetAccessibilityMode();
}

void AXPlatform::AddModeObserver(AXModeObserver* observer) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  observers_.AddObserver(observer);
}

void AXPlatform::RemoveModeObserver(AXModeObserver* observer) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  observers_.RemoveObserver(observer);
}

void AXPlatform::NotifyModeAdded(AXMode mode) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  observers_.Notify(&AXModeObserver::OnAXModeAdded, mode);
}

void AXPlatform::NotifyAssistiveTechChanged(AssistiveTech assistive_tech) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  if (active_assistive_tech_ == assistive_tech) {
    return;
  }
  active_assistive_tech_ = assistive_tech;
  observers_.Notify(&AXModeObserver::OnAssistiveTechChanged, assistive_tech);
}

bool AXPlatform::IsScreenReaderActive() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  return IsScreenReader(active_assistive_tech_);
}

bool AXPlatform::JawsNeedsTabSelectionEvent() const {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  return jaws_needs_tab_selection_event_;
}

void AXPlatform::SetJawsNeedsTabSelectionEvent(bool needs_event) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  jaws_needs_tab_selection_event_ = needs_event;
}

bool AXPlatform::IsCaretBrowsingEnabled() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  return caret_browsing_enabled_;
}

void AXPlatform::SetCaretBrowsingState(bool enabled) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  caret_browsing_enabled_ = enabled;
}

#if BUILDFLAG(IS_WIN)
const std::string& AXPlatform::GetProductName() const {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  RetrieveProductStringsIfNeeded();
  return product_strings_->product_name;
}

const std::string& AXPlatform::GetProductVersion() const {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  RetrieveProductStringsIfNeeded();
  return product_strings_->product_version;
}

const std::string& AXPlatform::GetToolkitVersion() const {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  RetrieveProductStringsIfNeeded();
  return product_strings_->toolkit_version;
}

void AXPlatform::DisableActiveUiaProvider() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  if (!uia_provider_enabled_) {
    return;  // Already disabled.
  }

  uia_provider_enabled_ = false;

  // We must call this *after* we disabled the UIA provider to ensure that we
  // don't respond with the same provider to a re-entrant WM_GETOBJECT call. See
  // https://learn.microsoft.com/en-us/windows/win32/api/uiautomationcoreapi/nf-uiautomationcoreapi-uiadisconnectallproviders
  // for more info.
  HRESULT hr = ::UiaDisconnectAllProviders();
  CHECK(SUCCEEDED(hr), base::NotFatalUntil::M163);
}

bool AXPlatform::IsUiaProviderEnabled() const {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  return uia_provider_enabled_;
}

void AXPlatform::SetUiaClientServiced(bool uia_client_serviced) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  has_serviced_uia_clients_ = uia_client_serviced;
}

bool AXPlatform::HasServicedUiaClients() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  return has_serviced_uia_clients_;
}

void AXPlatform::SetMsaaRequested() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  msaa_requested_ = true;
}

void AXPlatform::SetUiaRequested() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  uia_requested_ = true;
}

std::optional<AXPlatform::ActiveClientApi> AXPlatform::GetRequestedClientApi()
    const {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  if (msaa_requested_ && uia_requested_) {
    return ActiveClientApi::kBoth;
  }
  if (uia_requested_) {
    return ActiveClientApi::kUiaOnly;
  }
  if (msaa_requested_) {
    return ActiveClientApi::kMsaaOnly;
  }
  return std::nullopt;
}

void AXPlatform::SetMsaaActive() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  msaa_active_ = true;
}

void AXPlatform::SetUiaActive() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  uia_active_ = true;
}

std::optional<AXPlatform::ActiveClientApi> AXPlatform::GetActiveClientApi()
    const {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  if (msaa_active_ && uia_active_) {
    return ActiveClientApi::kBoth;
  }
  if (uia_active_) {
    return ActiveClientApi::kUiaOnly;
  }
  if (msaa_active_) {
    return ActiveClientApi::kMsaaOnly;
  }
  return std::nullopt;
}
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_WIN)
void AXPlatform::OnScreenReaderHoneyPotQueried() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  // We used to trust this as a signal that a screen reader is running, but it's
  // been abused. Now only enable accessibility if we detect that the name is
  // also used. Do not do the same for location and role, as the Windows Text
  // Services Framework (MSTSF) has been known to check the role of each new
  // window; see https://crbug.com/416429182.
  if (screen_reader_honeypot_queried_) {
    return;
  }
  screen_reader_honeypot_queried_ = true;
  if (is_name_used_) {
    OnPropertiesUsedInWebContent();
  }
}
#endif  // BUILDFLAG(IS_WIN)

void AXPlatform::OnMinimalPropertiesUsed(bool is_name_used) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  delegate_->OnMinimalPropertiesUsed();
#if BUILDFLAG(IS_WIN)
  // See OnScreenReaderHoneyPotQueried, above.
  if (!is_name_used || is_name_used_) {
    return;
  }
  is_name_used_ = true;
  if (screen_reader_honeypot_queried_) {
    OnPropertiesUsedInWebContent();
    return;
  }
#endif
}

void AXPlatform::OnPropertiesUsedInBrowserUI() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  delegate_->OnPropertiesUsedInBrowserUI();
}

void AXPlatform::OnPropertiesUsedInWebContent() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  delegate_->OnPropertiesUsedInWebContent();
}

void AXPlatform::OnInlineTextBoxesUsedInWebContent() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  delegate_->OnInlineTextBoxesUsedInWebContent();
}

void AXPlatform::OnExtendedPropertiesUsedInWebContent() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  delegate_->OnExtendedPropertiesUsedInWebContent();
}

void AXPlatform::OnHTMLAttributesUsed() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  delegate_->OnHTMLAttributesUsed();
}

void AXPlatform::OnActionFromAssistiveTech() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  delegate_->OnActionFromAssistiveTech();
}

void AXPlatform::DetachFromThreadForTesting() {
  DETACH_FROM_THREAD(thread_checker_);
}

std::optional<AXNodeID> AXPlatform::GetActivePopupAxUniqueId() const {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  return active_popup_ax_unique_id_;
}

void AXPlatform::SetActivePopupAxUniqueId(
    std::optional<AXNodeID> ax_unique_id) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  // When an instance of autofill popup hides, the caller of popup hide should
  // make sure active_popup_ax_unique_id_ is cleared. The assumption is that
  // there can only be one active autofill popup existing at a time. If on
  // popup showing, we encounter active_popup_ax_unique_id_ is already set,
  // this would indicate two autofill popups are showing at the same time or
  // previous on popup hide call did not clear the variable, so we should fail
  // via CHECK here.
  CHECK(!active_popup_ax_unique_id_, base::NotFatalUntil::M163);

  active_popup_ax_unique_id_ = ax_unique_id;
}

void AXPlatform::ClearActivePopupAxUniqueId() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  active_popup_ax_unique_id_ = std::nullopt;
}

#if BUILDFLAG(IS_WIN)
void AXPlatform::RetrieveProductStringsIfNeeded() const {
  if (!product_strings_) {
    product_strings_ = delegate_->GetProductStrings();
  }
}
#endif  // BUILDFLAG(IS_WIN)

}  // namespace ui
