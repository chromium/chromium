// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/form_saver_impl.h"

#include <memory>
#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "components/affiliations/core/browser/affiliation_utils.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_manager_util.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "url/gurl.h"
#include "url/origin.h"

using autofill::FormData;
using autofill::FormFieldData;

namespace password_manager {

namespace {

// Remove all information from |form| that is not required for signature
// calculation.
void SanitizeFormData(FormData* form) {
  form->set_main_frame_origin(url::Origin());
  std::vector<FormFieldData> fields = form->ExtractFields();
  for (FormFieldData& field : fields) {
    field.set_label({});
    field.set_value({});
    field.set_autocomplete_attribute({});
    field.set_options({});
    field.set_pattern({});
    field.set_placeholder({});
    field.set_css_classes({});
    field.set_id_attribute({});
    field.set_name_attribute({});
  }
  form->set_fields(std::move(fields));
}

// Do the clean up of |matches| after |pending| was just pushed to the store.
void PostProcessMatches(const PasswordForm& pending,
                        const std::vector<raw_ptr<const PasswordForm>>& matches,
                        const std::u16string& old_password,
                        PasswordStoreInterface* store) {
  DCHECK(!pending.blocked_by_user);

  // Update existing matches in the password store.
  for (const password_manager::PasswordForm* match : matches) {
    if (match->IsFederatedCredential() ||
        ArePasswordFormUniqueKeysEqual(pending, *match)) {
      continue;
    }
    const password_manager_util::GetLoginMatchType match_type =
        password_manager_util::GetMatchType(*match);
    // Matches that are only grouped (not also PSL or affiliated) belong to
    // other domains and must not be modified or removed when saving a
    // credential for the current site.
    if (match_type == password_manager_util::GetLoginMatchType::kGrouped) {
      continue;
    }
    // Delete obsolete empty username credentials.
    const bool same_password = match->password_value == pending.password_value;
    const bool username_was_added =
        match->username_value.empty() && !pending.username_value.empty();
    const bool is_affiliated_android_match =
        match_type == password_manager_util::GetLoginMatchType::kAffiliated &&
        affiliations::IsValidAndroidFacetURI(match->signon_realm);
    // TODO(crbug.com/40262259): include affiliated website matches when Android
    // supports them.
    if (same_password && username_was_added &&
        (match_type == password_manager_util::GetLoginMatchType::kExact ||
         is_affiliated_android_match)) {
      store->RemoveLogin(FROM_HERE, password_manager::FromPasswordForm(*match));
      continue;
    }
    const bool same_username = match->username_value == pending.username_value;
    if (same_username) {
      // Maybe update the password value.
      const bool form_has_old_password = match->password_value == old_password;
      if (form_has_old_password) {
        PasswordForm form_to_update = *match;
        form_to_update.password_value = pending.password_value;
        form_to_update.date_password_modified = base::Time::Now();
        if (std::optional<std::u16string> backup_password =
                pending.GetPasswordBackup()) {
          form_to_update.SetPasswordBackupNote(backup_password.value());
        } else {
          // Since we've updated the old password and there is no new backup
          // password, the backup password is now obsolete.
          form_to_update.DeletePasswordBackupNote();
        }
        form_to_update.actor_login_approved |= pending.actor_login_approved;
        SanitizeFormData(&form_to_update.form_data);
        store->UpdateLogin(
            password_manager::FromPasswordForm(std::move(form_to_update)));
      }
    }
  }
}

}  // namespace

FormSaverImpl::FormSaverImpl(PasswordStoreInterface* store) : store_(store) {}

FormSaverImpl::~FormSaverImpl() = default;

PasswordForm FormSaverImpl::Blocklist(PasswordFormDigest digest) {
  PasswordForm blocklisted =
      password_manager_util::MakeNormalizedBlocklistedForm(std::move(digest));
  blocklisted.date_created = base::Time::Now();
  store_->AddLogin(password_manager::FromPasswordForm(blocklisted));
  return blocklisted;
}

void FormSaverImpl::Unblocklist(const PasswordFormDigest& digest) {
  store_->Unblocklist(digest);
}

void FormSaverImpl::Save(
    PasswordForm pending,
    const std::vector<raw_ptr<const PasswordForm>>& matches,
    const std::u16string& old_password) {
  SanitizeFormData(&pending.form_data);
  pending.date_password_modified = base::Time::Now();
  store_->AddLogin(password_manager::FromPasswordForm(pending));
  // Update existing matches in the password store.
  PostProcessMatches(pending, matches, old_password, store_);
}

void FormSaverImpl::Update(
    PasswordForm pending,
    const std::vector<raw_ptr<const PasswordForm>>& matches,
    const std::u16string& old_password) {
  SanitizeFormData(&pending.form_data);
  if (old_password != pending.password_value) {
    pending.date_password_modified = base::Time::Now();
  }
  store_->UpdateLogin(password_manager::FromPasswordForm(pending));
  // Update existing matches in the password store.
  PostProcessMatches(pending, matches, old_password, store_);
}

void FormSaverImpl::UpdateWithoutPostProcessing(PasswordForm pending) {
  SanitizeFormData(&pending.form_data);
  store_->UpdateLogin(password_manager::FromPasswordForm(std::move(pending)));
}

void FormSaverImpl::UpdateReplace(
    PasswordForm pending,
    const std::vector<raw_ptr<const PasswordForm>>& matches,
    const std::u16string& old_password,
    const PasswordForm& old_unique_key) {
  SanitizeFormData(&pending.form_data);
  pending.date_password_modified = base::Time::Now();
  store_->UpdateLoginWithPrimaryKey(
      password_manager::FromPasswordForm(pending),
      password_manager::FromPasswordForm(old_unique_key));
  // Update existing matches in the password store.
  PostProcessMatches(pending, matches, old_password, store_);
}

void FormSaverImpl::Remove(const PasswordForm& form) {
  store_->RemoveLogin(FROM_HERE, password_manager::FromPasswordForm(form));
}

std::unique_ptr<FormSaver> FormSaverImpl::Clone() {
  return std::make_unique<FormSaverImpl>(store_);
}

}  // namespace password_manager
