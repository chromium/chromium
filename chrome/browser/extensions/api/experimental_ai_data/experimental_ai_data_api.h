// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_EXPERIMENTAL_AI_DATA_EXPERIMENTAL_AI_DATA_API_H_
#define CHROME_BROWSER_EXTENSIONS_API_EXPERIMENTAL_AI_DATA_EXPERIMENTAL_AI_DATA_API_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/types/expected.h"
#include "chrome/browser/ai/ai_data_keyed_service.h"
#include "chrome/common/extensions/api/experimental_ai_data.h"
#include "extensions/browser/extension_function.h"
#include "extensions/browser/screenshot_access.h"

namespace extensions {

// Base class for all experimental AI data functions.
class ExperimentalAiDataApiFunction : public ExtensionFunction {
 public:
  ExperimentalAiDataApiFunction();

  ExperimentalAiDataApiFunction(const ExperimentalAiDataApiFunction&) = delete;
  ExperimentalAiDataApiFunction& operator=(
      const ExperimentalAiDataApiFunction&) = delete;

 protected:
  ~ExperimentalAiDataApiFunction() override;

  // Observe the target page until the response, plus the first
  // `max_tabs_for_text_collection` tabs in tab order whose text the service
  // will collect.
  // Other tabs contribute only metadata and do not need page guards.
  // When `capture_screenshot` is true, also enforces screenshot access
  // restrictions before and after collection.
  std::optional<std::string> StartDataCollection(
      content::WebContents* web_contents,
      bool capture_screenshot,
      int max_tabs_for_text_collection = 0);
  std::optional<std::string> GetDataCollectionError() const;

  // Called when data collection is complete to return a result to the
  // extension.
  void OnDataCollected(AiDataKeyedService::AiData browser_collected_data);
  bool PreRunValidation(std::string* error) override;

  // Resolves the target tab in the caller's regular profile. Virtual so unit
  // tests can supply a WebContents without a browser window.
  virtual content::WebContents* GetTabById(int tab_id);

  // Checks screenshot preferences and DLP restrictions. Virtual so unit tests
  // can simulate restrictions changing during capture.
  virtual base::expected<void, ScreenshotAccessError> CheckScreenshotAccess(
      content::WebContents* web_contents) const;

 private:
  class CollectionPageGuard;
  std::vector<std::unique_ptr<CollectionPageGuard>> collection_page_guards_;
  bool capture_screenshot_ = false;
};

// Collects data from the user for a private AI extension.
class ExperimentalAiDataGetAiDataFunction
    : public ExperimentalAiDataApiFunction {
 public:
  ExperimentalAiDataGetAiDataFunction();

  ExperimentalAiDataGetAiDataFunction(
      const ExperimentalAiDataGetAiDataFunction&) = delete;
  ExperimentalAiDataGetAiDataFunction& operator=(
      const ExperimentalAiDataGetAiDataFunction&) = delete;

 protected:
  ~ExperimentalAiDataGetAiDataFunction() override;
  ResponseAction Run() override;

  DECLARE_EXTENSION_FUNCTION("experimentalAiData.getAiData",
                             EXPERIMENTALAIDATA_PRIVATE_GETAIDATA)
};

// Collects data from the user for a private AI extension. This flavor allows
// specifying the data to collect.
class ExperimentalAiDataGetAiDataWithSpecifierFunction
    : public ExperimentalAiDataApiFunction {
 public:
  ExperimentalAiDataGetAiDataWithSpecifierFunction();

  ExperimentalAiDataGetAiDataWithSpecifierFunction(
      const ExperimentalAiDataGetAiDataFunction&) = delete;
  ExperimentalAiDataGetAiDataWithSpecifierFunction& operator=(
      const ExperimentalAiDataGetAiDataFunction&) = delete;

 protected:
  ~ExperimentalAiDataGetAiDataWithSpecifierFunction() override;
  ResponseAction Run() override;

  DECLARE_EXTENSION_FUNCTION("experimentalAiData.getAiDataWithSpecifier",
                             EXPERIMENTALAIDATA_PRIVATE_GETAIDATAWITHSPECIFIER)
};

// Fetches the text surrounding the current selection in the target tab.
class ExperimentalAiDataGetTextSurroundingSelectionFunction
    : public ExperimentalAiDataApiFunction {
 public:
  ExperimentalAiDataGetTextSurroundingSelectionFunction();

  ExperimentalAiDataGetTextSurroundingSelectionFunction(
      const ExperimentalAiDataGetTextSurroundingSelectionFunction&) = delete;
  ExperimentalAiDataGetTextSurroundingSelectionFunction& operator=(
      const ExperimentalAiDataGetTextSurroundingSelectionFunction&) = delete;

 protected:
  ~ExperimentalAiDataGetTextSurroundingSelectionFunction() override;

  // ExtensionFunction:
  ResponseAction Run() override;

 private:
  void OnSurroundingTextReceived(const std::u16string& content,
                                 uint32_t start_offset,
                                 uint32_t end_offset);
  void OnSurroundingTextRequestDropped();

  DECLARE_EXTENSION_FUNCTION("experimentalAiData.getTextSurroundingSelection",
                             EXPERIMENTALAIDATA_GETTEXTSURROUNDINGSELECTION)
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_EXPERIMENTAL_AI_DATA_EXPERIMENTAL_AI_DATA_API_H_
