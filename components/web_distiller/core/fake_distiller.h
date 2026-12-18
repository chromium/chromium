// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_WEB_DISTILLER_CORE_FAKE_DISTILLER_H_
#define COMPONENTS_WEB_DISTILLER_CORE_FAKE_DISTILLER_H_

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "components/web_distiller/core/article_entry.h"
#include "components/web_distiller/core/distiller.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "url/gurl.h"

class GURL;

namespace web_distiller {
namespace test {

class MockDistillerFactory : public DistillerFactory {
 public:
  MockDistillerFactory();
  ~MockDistillerFactory() override;
  MOCK_METHOD0(CreateDistillerImpl, Distiller*());
  std::unique_ptr<Distiller> CreateDistiller() override {
    return std::unique_ptr<Distiller>(CreateDistillerImpl());
  }
};

class FakeDistiller : public Distiller {
 public:
  // If execute_callback is true, when DistillPage is called, a task will
  // immediately be posted to execute the callback with a simple
  // DistilledArticleProto.
  explicit FakeDistiller(bool execute_callback);
  // TODO(yfriedman): Drop execute_callback from this and give the option of
  // "auto-distilling" or calling the provided closure.
  FakeDistiller(bool execute_callback,
                base::OnceClosure distillation_initiated_callback);
  ~FakeDistiller() override;
  MOCK_METHOD0(Die, void());

  void DistillPage(const GURL& url,
                   std::unique_ptr<DistillerPage> distiller_page,
                   DistillationFinishedCallback article_callback) override;

  void RunDistillerCallback(
      std::unique_ptr<DistilledArticleProto> proto,
      DistillationParseResult result = DistillationParseResult::kSuccess);

  GURL GetUrl() { return url_; }

  const DistillationFinishedCallback& GetArticleCallback() const {
    return article_callback_;
  }

 private:
  void PostDistillerCallback(std::unique_ptr<DistilledArticleProto> proto,
                             DistillationParseResult result);
  void RunDistillerCallbackInternal(
      std::unique_ptr<DistilledArticleProto> proto,
      DistillationParseResult result);

  bool execute_callback_;
  GURL url_;
  DistillationFinishedCallback article_callback_;
  bool destruction_allowed_;
  // Used to notify when distillation is complete.
  base::OnceClosure distillation_initiated_callback_;

  base::WeakPtrFactory<FakeDistiller> weak_ptr_factory_{this};
};

}  // namespace test
}  // namespace web_distiller

#endif  // COMPONENTS_WEB_DISTILLER_CORE_FAKE_DISTILLER_H_
