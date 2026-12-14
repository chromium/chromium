// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_CORE_BROWSER_DICE_RESPONSE_PARAMS_H_
#define COMPONENTS_SIGNIN_CORE_BROWSER_DICE_RESPONSE_PARAMS_H_

#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "components/signin/public/identity_manager/tribool.h"
#include "google_apis/gaia/gaia_id.h"

namespace signin {

enum class DiceAction {
  NONE,
  SIGNIN,      // Sign in an account.
  SIGNOUT,     // Sign out of all sessions.
  ENABLE_SYNC  // Enable Sync on a signed-in account.
};

// Struct describing the parameters received in the Dice response header.
struct DiceResponseParams {
  struct AccountInfo {
    static constexpr int kInvalidSessionIndex = -1;

    AccountInfo();
    AccountInfo(const GaiaId& gaia_id,
                const std::string& email,
                int session_index);
    ~AccountInfo();
    AccountInfo(const AccountInfo&);

    bool IsValid() const;

    friend bool operator==(const AccountInfo&, const AccountInfo&) = default;

    // Gaia ID of the account.
    GaiaId gaia_id;
    // Email of the account.
    std::string email;
    // Session index for the account.
    int session_index = kInvalidSessionIndex;
  };

  // Parameters for the SIGNIN action.
  struct SigninInfo {
    // Information for a single account being signed in.
    struct SigninAccount {
      SigninAccount();
      SigninAccount(AccountInfo account_info,
                    std::string authorization_code,
                    bool no_authorization_code,
                    std::string supported_algorithms_for_token_binding,
                    bool mtls_token_binding,
                    std::string token_binding_provider_key = {});
      SigninAccount(const SigninAccount&);
      ~SigninAccount();

      bool IsValid() const;

      // AccountInfo of the account signed in.
      AccountInfo account_info;
      // Authorization code to fetch a refresh token.
      std::string authorization_code;
      // Whether Dice response contains the 'no_authorization_code' header
      // value. If true then LSO was unavailable for provision of auth code.
      bool no_authorization_code = false;
      // If the account is eligible for token binding, this string is non-empty
      // and contains a list of supported binding algorithms separated by space.
      std::string supported_algorithms_for_token_binding;
      // If true then mTLS endpoints should be used for getting the LST and
      // exchanging the LST for access tokens.
      bool mtls_token_binding = false;
      // If non-empty, the thumbprint of a pre-provisioned DBSC key (attested by
      // an Identity Provider during DBSC-SSO) that the refresh token should be
      // bound to.
      std::string token_binding_provider_key;
    };

    // Metadata for Linked Accounts.
    struct LinkedAccountsMetadata {
      friend bool operator==(const LinkedAccountsMetadata&,
                             const LinkedAccountsMetadata&) = default;

      bool IsValid() const;

      // Whether the primary account is connected to the accounts added
      // within this sign-in event.
      Tribool primary_is_connected = Tribool::kUnknown;
      // The Gaia ID of the account that initiated the sign-in event.
      GaiaId initiator_id;
    };

    SigninInfo();
    SigninInfo(const SigninInfo&) = delete;
    SigninInfo& operator=(const SigninInfo&) = delete;
    SigninInfo(SigninInfo&&);
    SigninInfo& operator=(SigninInfo&&);
    ~SigninInfo();

    bool IsValid() const;

    // Returns the initiator account, or the first account if there is only one
    // and no initiator is specified. Returns nullptr if no match is found.
    const SigninAccount* GetInitiator() const;

    void AddAccount(SigninAccount account);

    const std::vector<SigninAccount>& accounts() const { return accounts_; }

    const LinkedAccountsMetadata& linked_accounts_metadata() const {
      return linked_accounts_metadata_;
    }

    void set_linked_accounts_metadata(LinkedAccountsMetadata metadata) {
      linked_accounts_metadata_ = std::move(metadata);
    }

   private:
    LinkedAccountsMetadata linked_accounts_metadata_;
    std::vector<SigninAccount> accounts_;
  };

  // Parameters for the SIGNOUT action.
  struct SignoutInfo {
    SignoutInfo();
    SignoutInfo(const SignoutInfo&);
    ~SignoutInfo();

    bool IsValid() const;

    // Account infos for the accounts signed out.
    std::vector<AccountInfo> account_infos;
  };

  // Parameters for the ENABLE_SYNC action.
  struct EnableSyncInfo {
    EnableSyncInfo();
    EnableSyncInfo(const EnableSyncInfo&);
    ~EnableSyncInfo();

    bool IsValid() const;

    // AccountInfo of the account enabling Sync.
    AccountInfo account_info;
  };

  DiceResponseParams();

  DiceResponseParams(const DiceResponseParams&) = delete;
  DiceResponseParams& operator=(const DiceResponseParams&) = delete;

  DiceResponseParams(DiceResponseParams&&);
  DiceResponseParams& operator=(DiceResponseParams&&);

  ~DiceResponseParams();

  bool IsValid() const;

  // Returns the action corresponding to the current data in the variant.
  DiceAction user_intention() const;

  const SigninInfo* signin_info() const;
  const SignoutInfo* signout_info() const;
  const EnableSyncInfo* enable_sync_info() const;

  SigninInfo* signin_info();
  SignoutInfo* signout_info();
  EnableSyncInfo* enable_sync_info();

  std::variant<std::monostate, SigninInfo, SignoutInfo, EnableSyncInfo> data;
};

}  // namespace signin

#endif  // COMPONENTS_SIGNIN_CORE_BROWSER_DICE_RESPONSE_PARAMS_H_
