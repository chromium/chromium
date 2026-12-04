// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/values.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/file_system_chooser_test_helpers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace policy {

namespace {

struct PickerResult {
  std::string result;
  ui::SelectFileDialog::Type dialog_type = ui::SelectFileDialog::SELECT_NONE;
};

class FileSystemAccessPolicyTest : public PolicyTest {
 protected:
  // PolicyTest:
  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    url_ = embedded_test_server()->GetURL("/title1.html");
    ASSERT_TRUE(NavigateToUrl(url_, this));
  }

  void SetReadBlockedForUrls(std::string_view pattern) {
    PolicyMap policies;
    SetPolicy(&policies, key::kFileSystemReadBlockedForUrls,
              base::Value(base::ListValue().Append(pattern)));
    UpdateProviderPolicy(policies);
  }

  // Calls `showOpenFilePicker()` with a fake dialog that cancels. Returns the
  // rejection name and the dialog type (`SELECT_NONE` if no dialog was
  // created).
  PickerResult ShowOpenFilePicker() {
    content::SelectFileDialogParams params;
    ui::ScopedSetSelectFileDialogFactory factory(
        std::make_unique<content::CancellingSelectFileDialogFactory>(&params));
    static constexpr char kShowOpenFilePickerScript[] =
        "self.showOpenFilePicker().then(() => 'ok', e => e.name)";
    std::string result =
        content::EvalJs(chrome_test_utils::GetActiveWebContents(this),
                        kShowOpenFilePickerScript)
            .ExtractString();
    return {std::move(result), params.type};
  }

  GURL url_;
};

IN_PROC_BROWSER_TEST_F(FileSystemAccessPolicyTest,
                       ReadBlockedForUrlsBlocksListedOrigin) {
  // Unset: the picker opens and the fake dialog cancels it.
  PickerResult picker = ShowOpenFilePicker();
  EXPECT_EQ(picker.result, "AbortError");
  EXPECT_EQ(picker.dialog_type, ui::SelectFileDialog::SELECT_OPEN_FILE);

  SetReadBlockedForUrls(url::Origin::Create(url_).Serialize());
  picker = ShowOpenFilePicker();
  EXPECT_EQ(picker.result, "NotAllowedError");
  EXPECT_EQ(picker.dialog_type, ui::SelectFileDialog::SELECT_NONE);

  // `dynamic_refresh`: clearing the policy opens the picker again.
  UpdateProviderPolicy(PolicyMap());
  picker = ShowOpenFilePicker();
  EXPECT_EQ(picker.result, "AbortError");
  EXPECT_EQ(picker.dialog_type, ui::SelectFileDialog::SELECT_OPEN_FILE);
}

IN_PROC_BROWSER_TEST_F(FileSystemAccessPolicyTest,
                       ReadBlockedForUrlsIgnoresOtherOrigins) {
  SetReadBlockedForUrls("https://www.example.com");
  PickerResult picker = ShowOpenFilePicker();
  EXPECT_EQ(picker.result, "AbortError");
  EXPECT_EQ(picker.dialog_type, ui::SelectFileDialog::SELECT_OPEN_FILE);
}

}  // namespace

}  // namespace policy
