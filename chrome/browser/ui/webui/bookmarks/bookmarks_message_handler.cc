// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/bookmarks/bookmarks_message_handler.h"

#include <string_view>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/uuid.h"
#include "base/values.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/prefs/incognito_mode_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/undo/bookmark_undo_service_factory.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/undo/bookmark_undo_service.h"
#include "components/undo/undo_manager.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"

BookmarksMessageHandler::BookmarksMessageHandler() = default;

BookmarksMessageHandler::~BookmarksMessageHandler() = default;

void BookmarksMessageHandler::RegisterMessages() {
  web_ui()->RegisterMessageCallback(
      "getIncognitoAvailability",
      base::BindRepeating(
          &BookmarksMessageHandler::HandleGetIncognitoAvailability,
          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "getCanEditBookmarks",
      base::BindRepeating(&BookmarksMessageHandler::HandleGetCanEditBookmarks,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "openBookmarks",
      base::BindRepeating(&BookmarksMessageHandler::HandleOpenBookmarks,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "undo", base::BindRepeating(&BookmarksMessageHandler::HandleUndo,
                                  base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "redo", base::BindRepeating(&BookmarksMessageHandler::HandleRedo,
                                  base::Unretained(this)));
}

void BookmarksMessageHandler::OnJavascriptAllowed() {
  Profile* profile = Profile::FromWebUI(web_ui());
  CHECK(!profile->IsGuestSession());

  pref_change_registrar_.Init(profile->GetPrefs());
  pref_change_registrar_.Add(
      policy::policy_prefs::kIncognitoModeAvailability,
      base::BindRepeating(&BookmarksMessageHandler::UpdateIncognitoAvailability,
                          base::Unretained(this)));
  pref_change_registrar_.Add(
      bookmarks::prefs::kEditBookmarksEnabled,
      base::BindRepeating(&BookmarksMessageHandler::UpdateCanEditBookmarks,
                          base::Unretained(this)));
}

void BookmarksMessageHandler::OnJavascriptDisallowed() {
  pref_change_registrar_.RemoveAll();
}

int BookmarksMessageHandler::GetIncognitoAvailability() {
  // `IncognitoModePrefs::GetAvailability()` resolves the availability of both
  // standard Incognito mode and Enterprise Isolated Mode, which replaces
  // Incognito and takes precedence over the IncognitoModeAvailability
  // preference.
  return static_cast<int>(
      IncognitoModePrefs::GetAvailability(Profile::FromWebUI(web_ui())));
}

void BookmarksMessageHandler::HandleGetIncognitoAvailability(
    const base::ListValue& args) {
  CHECK_EQ(1U, args.size());
  const base::Value& callback_id = args[0];

  AllowJavascript();

  ResolveJavascriptCallback(callback_id,
                            base::Value(GetIncognitoAvailability()));
}

void BookmarksMessageHandler::UpdateIncognitoAvailability() {
  FireWebUIListener("incognito-availability-changed",
                    base::Value(GetIncognitoAvailability()));
}

bool BookmarksMessageHandler::CanEditBookmarks() {
  PrefService* prefs = Profile::FromWebUI(web_ui())->GetPrefs();
  return prefs->GetBoolean(bookmarks::prefs::kEditBookmarksEnabled);
}

void BookmarksMessageHandler::HandleGetCanEditBookmarks(
    const base::ListValue& args) {
  CHECK_EQ(1U, args.size());
  const base::Value& callback_id = args[0];

  AllowJavascript();

  ResolveJavascriptCallback(callback_id, base::Value(CanEditBookmarks()));
}

void BookmarksMessageHandler::UpdateCanEditBookmarks() {
  FireWebUIListener("can-edit-bookmarks-changed",
                    base::Value(CanEditBookmarks()));
}

void BookmarksMessageHandler::HandleUndo(const base::ListValue& args) {
  if (!args.empty() || !CanEditBookmarks()) {
    return;
  }
  if (BookmarkUndoService* undo_service =
          BookmarkUndoServiceFactory::GetForProfile(
              Profile::FromWebUI(web_ui()))) {
    undo_service->undo_manager()->Undo();
  }
}

void BookmarksMessageHandler::HandleRedo(const base::ListValue& args) {
  if (!args.empty() || !CanEditBookmarks()) {
    return;
  }
  if (BookmarkUndoService* undo_service =
          BookmarkUndoServiceFactory::GetForProfile(
              Profile::FromWebUI(web_ui()))) {
    undo_service->undo_manager()->Redo();
  }
}

const bookmarks::BookmarkNode* BookmarksMessageHandler::ResolveBookmarkNode(
    bookmarks::BookmarkModel* model,
    std::string_view id_str) const {
  if (!model) {
    return nullptr;
  }
  base::Uuid uuid = base::Uuid::ParseLowercase(id_str);
  if (!uuid.is_valid()) {
    return nullptr;
  }
  if (const bookmarks::BookmarkNode* node = model->GetNodeByUuid(
          uuid,
          bookmarks::BookmarkModel::NodeTypeForUuidLookup::kAccountNodes)) {
    return node;
  }
  return model->GetNodeByUuid(
      uuid,
      bookmarks::BookmarkModel::NodeTypeForUuidLookup::kLocalOrSyncableNodes);
}

void BookmarksMessageHandler::HandleOpenBookmarks(const base::ListValue& args) {
  if (args.size() < 3U || !args[0].is_list() || !args[1].is_int() ||
      !args[2].is_int()) {
    return;
  }
  const auto disposition =
      static_cast<ui::mojom::WindowOpenDisposition>(args[1].GetInt());
  if (!ui::mojom::IsKnownEnumValue(disposition) ||
      disposition == ui::mojom::WindowOpenDisposition::kUnknown) {
    return;
  }
  const int raw_context = args[2].GetInt();
  if (raw_context < 0 ||
      raw_context > static_cast<int>(OpenAllBookmarksContext::kMaxValue)) {
    return;
  }
  const auto context = static_cast<OpenAllBookmarksContext>(raw_context);

  Profile* profile = Profile::FromWebUI(web_ui());
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(profile);
  if (!model || !model->loaded()) {
    return;
  }

  std::vector<raw_ptr<const bookmarks::BookmarkNode>> nodes;
  for (const auto& val : args[0].GetList()) {
    if (!val.is_string()) {
      continue;
    }
    if (const bookmarks::BookmarkNode* node =
            ResolveBookmarkNode(model, val.GetString())) {
      nodes.push_back(node);
    }
  }

  if (nodes.empty()) {
    return;
  }

  OpenBookmarks(profile, nodes, disposition, context);
}
