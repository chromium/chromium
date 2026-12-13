// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/signin/model/ios_chrome_signin_client.h"

#import <utility>

#import "base/check.h"
#import "base/feature_list.h"
#import "base/memory/scoped_refptr.h"
#import "components/browser_actuator/public/features.h"
#import "components/signin/ios/browser/wait_for_network_callback_helper_ios.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/identity_manager/primary_account_change_event.h"
#import "google_apis/gaia/gaia_auth_fetcher.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/app/tests_hook.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/profile/profile_attributes_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_attributes_storage_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_manager_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_group.h"
#import "ios/chrome/browser/signin/model/gaia_auth_fetcher_ios.h"
#import "ios/chrome/common/channel_info.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"

namespace {

class IOSChromeOAuthConsumerRegistry : public signin::OAuthConsumerRegistry {
 protected:
  signin::OAuthConsumer GetOAuthConsumerForGlicUserStatus() const override {
    NOTREACHED();
  }

  signin::OAuthConsumer GetOAuthConsumerForGlicInvokeApi() const override {
    NOTREACHED();
  }

  signin::OAuthConsumer GetOAuthConsumerForSkillsService() const override {
    NOTREACHED();
  }

  signin::OAuthConsumer GetOAuthConsumerForContextualTasks() const override {
    NOTREACHED();
  }

  signin::OAuthConsumer GetOAuthConsumerForIndigo() const override {
    NOTREACHED();
  }

  signin::OAuthConsumer GetOAuthConsumerForDrivePickerHost() const override {
    NOTREACHED();
  }

  signin::OAuthConsumer GetOAuthConsumerForBrowserActuator() const override {
    CHECK(base::FeatureList::IsEnabled(browser_actuator::kBrowserActuator));

    return signin::OAuthConsumer(
        signin::oauth_consumer_name::kBrowserActuatorName,
        {browser_actuator::kBrowserActuatorOAuth2ScopeParam.Get()});
  }

  signin::OAuthConsumer GetOAuthConsumerForSiteTokenProvider() const override {
    NOTREACHED();
  }
};

}  // namespace

IOSChromeSigninClient::IOSChromeSigninClient(
    ProfileIOS* profile,
    scoped_refptr<HostContentSettingsMap> host_content_settings_map)
    : network_callback_helper_(
          std::make_unique<WaitForNetworkCallbackHelperIOS>()),
      profile_(profile),
      host_content_settings_map_(host_content_settings_map),
      oauth_consumer_registry_(
          std::make_unique<IOSChromeOAuthConsumerRegistry>()) {
  CHECK(profile_);
}

IOSChromeSigninClient::~IOSChromeSigninClient() {}

void IOSChromeSigninClient::Shutdown() {
  network_callback_helper_.reset();
}

PrefService* IOSChromeSigninClient::GetPrefs() {
  return profile_->GetPrefs();
}

scoped_refptr<network::SharedURLLoaderFactory>
IOSChromeSigninClient::GetURLLoaderFactory() {
  return profile_->GetSharedURLLoaderFactory();
}

network::mojom::CookieManager* IOSChromeSigninClient::GetCookieManager() {
  return profile_->GetCookieManager();
}

network::mojom::NetworkContext* IOSChromeSigninClient::GetNetworkContext() {
  return profile_->GetNetworkContext();
}

void IOSChromeSigninClient::DoFinalInit() {}

bool IOSChromeSigninClient::AreSigninCookiesAllowed() {
  // There is no way for users to set the cookies content setting in iOS so
  // sign-in cookies will always be allowed.
  return true;
}

bool IOSChromeSigninClient::AreSigninCookiesDeletedOnExit() {
  // There is no way for users to set the cookies content setting in iOS so
  // sign-in cookies will not be deleted.
  return false;
}

void IOSChromeSigninClient::AddContentSettingsObserver(
    content_settings::Observer* observer) {
  host_content_settings_map_->AddObserver(observer);
}

void IOSChromeSigninClient::RemoveContentSettingsObserver(
    content_settings::Observer* observer) {
  host_content_settings_map_->RemoveObserver(observer);
}

bool IOSChromeSigninClient::AreNetworkCallsDelayed() {
  return network_callback_helper_->AreNetworkCallsDelayed();
}

void IOSChromeSigninClient::DelayNetworkCall(base::OnceClosure callback) {
  network_callback_helper_->DelayNetworkCall(std::move(callback));
}

std::unique_ptr<GaiaAuthFetcher> IOSChromeSigninClient::CreateGaiaAuthFetcher(
    GaiaAuthConsumer* consumer,
    gaia::GaiaSource source) {
  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory =
      GetURLLoaderFactory();
  if (std::unique_ptr<GaiaAuthFetcher> test_fetcher =
          tests_hook::CreateGaiaAuthFetcher(consumer, source,
                                            url_loader_factory, *profile_)) {
    return test_fetcher;
  }
  return std::make_unique<GaiaAuthFetcherIOS>(
      consumer, source, std::move(url_loader_factory), profile_);
}

version_info::Channel IOSChromeSigninClient::GetClientChannel() {
  return GetChannel();
}

void IOSChromeSigninClient::OnPrimaryAccountChanged(
    signin::PrimaryAccountChangeEvent event_details) {
  switch (event_details.GetEventTypeFor(signin::ConsentLevel::kSignin)) {
    case signin::PrimaryAccountChangeEvent::Type::kNone:
    case signin::PrimaryAccountChangeEvent::Type::kCleared:
      break;
    case signin::PrimaryAccountChangeEvent::Type::kSet:
      CHECK(event_details.GetSetPrimaryAccountAccessPoint().has_value());

      size_t tabs_count = 0;

      BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_);
      for (Browser* browser : browser_list->BrowsersOfType(
               BrowserList::BrowserType::kRegularAndInactive)) {
        tabs_count += browser->GetWebStateList()->count();
      }

      signin_metrics::RecordOpenTabCountOnSignin(signin::ConsentLevel::kSignin,
                                                 tabs_count);
  }
}

signin::OAuthConsumer IOSChromeSigninClient::GetOAuthConsumerFromId(
    signin::OAuthConsumerId oauth_consumer_id) const {
  return oauth_consumer_registry_->GetOAuthConsumerFromId(oauth_consumer_id);
}

bool IOSChromeSigninClient::IsAccountSignedInOnOtherProfile(
    const GaiaId& gaia_id) const {
  if (gaia_id.empty()) {
    return false;
  }
  ProfileManagerIOS* profile_manager =
      GetApplicationContext()->GetProfileManager();
  if (!profile_manager) {
    return false;
  }
  ProfileAttributesStorageIOS* storage =
      profile_manager->GetProfileAttributesStorage();
  if (!storage) {
    return false;
  }
  bool is_signed_in = false;
  storage->IterateOverProfileAttributes(base::BindRepeating(
      [](std::string_view current_profile_name, const GaiaId& gaia_id,
         bool& is_signed_in, const ProfileAttributesIOS& attrs) {
        if (attrs.GetProfileName() != current_profile_name &&
            attrs.GetGaiaId() == gaia_id) {
          is_signed_in = true;
          return ProfileAttributesStorageIOS::IterationResult::kTerminate;
        }
        return ProfileAttributesStorageIOS::IterationResult::kContinue;
      },
      profile_->GetProfileName(), gaia_id, std::ref(is_signed_in)));
  return is_signed_in;
}
