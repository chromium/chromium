// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PERFORMANCE_MANAGER_MECHANISMS_WORKING_SET_TRIMMER_CHROMEOS_H_
#define CHROME_BROWSER_PERFORMANCE_MANAGER_MECHANISMS_WORKING_SET_TRIMMER_CHROMEOS_H_

#include <memory>
#include <string>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/process/process_handle.h"
#include "base/sequence_checker.h"
#include "base/timer/elapsed_timer.h"
#include "chromeos/ash/experiences/arc/mojom/memory.mojom-forward.h"

namespace content {
class BrowserContext;
}  // namespace content

namespace performance_manager {

class ProcessNode;

namespace policies {
class WorkingSetTrimmerPolicyChromeOS;
}  // namespace policies

namespace mechanism {

enum class ArcVmReclaimType {
  kReclaimNone = 0,
  kReclaimGuestPageCaches,
  kReclaimAll,  // drop guest page caches and do zram reclaim
};

// WorkingSetTrimmerChromeOS reduces a ProcessNode's memory footprint by giving
// a hint to the OS that its memory may be reclaimed or trimmed. This class
// should not be constructed directly; it should be accessed via
// WorkingSetTrimmerChromeOS::GetInstance().
class WorkingSetTrimmerChromeOS {
 public:
  WorkingSetTrimmerChromeOS(const WorkingSetTrimmerChromeOS&) = delete;
  WorkingSetTrimmerChromeOS& operator=(const WorkingSetTrimmerChromeOS&) =
      delete;

  virtual ~WorkingSetTrimmerChromeOS();

  // Returns the singleton instance of WorkingSetTrimmerChromeOS.
  static WorkingSetTrimmerChromeOS* GetInstance();

  // Returns true if the kernel supports working set trimming.
  static bool PlatformSupportsWorkingSetTrim();

  void TrimWorkingSet(const ProcessNode* process_node);

 private:
  friend class base::NoDestructor<WorkingSetTrimmerChromeOS>;
  friend class policies::WorkingSetTrimmerPolicyChromeOS;
  friend class TestWorkingSetTrimmerChromeOS;
  friend class MockWorkingSetTrimmerChromeOS;
  using TrimArcVmWorkingSetCallback =
      base::OnceCallback<void(bool result, const std::string& failure_reason)>;

  // Creates the trimmer with the |context| for testing.
  static std::unique_ptr<WorkingSetTrimmerChromeOS> CreateForTesting(
      content::BrowserContext* context);

  // TrimWorkingSet based on ProcessId |pid|.
  void TrimWorkingSet(base::ProcessId pid);

  // Asks vm_concierge to trim ARCVM's memory in the same way as TrimWorkingSet.
  // The function must be called on the UI thread.
  // |callback| is invoked upon completion.
  // |page_limit| is the maximum number of pages to reclaim
  //             (arc::ArcSession::kNoPageLimit for no limit)
  // Note: made virtual to ease unit testing (redefine in derived mock).
  virtual void TrimArcVmWorkingSet(TrimArcVmWorkingSetCallback callback,
                                   ArcVmReclaimType reclaim_type,
                                   int page_limit);
  void OnDropArcVmCaches(TrimArcVmWorkingSetCallback callback,
                         ArcVmReclaimType reclaim_type,
                         int page_limit,
                         bool result);

  // |elapsed_timer| measures the time since the reclaim operation started.
  void OnArcVmMemoryGuestReclaim(
      std::unique_ptr<base::ElapsedTimer> elapsed_timer,
      TrimArcVmWorkingSetCallback callback,
      bool should_reclaim_from_host,
      int page_limit,
      arc::mojom::ReclaimResultPtr result);

  void LogErrorAndInvokeCallback(const char* error,
                                 TrimArcVmWorkingSetCallback callback);

  // The constructor is made private to prevent instantiation of this class
  // directly, it should always be retrieved via
  // WorkingSetTrimmerChromeOS::GetInstance().
  WorkingSetTrimmerChromeOS();

  SEQUENCE_CHECKER(sequence_checker_);

  raw_ptr<content::BrowserContext> context_for_testing_ = nullptr;
  bool is_trimming_arcvm_ = false;

  base::WeakPtrFactory<WorkingSetTrimmerChromeOS> weak_factory_{this};
};

}  // namespace mechanism
}  // namespace performance_manager

#endif  // CHROME_BROWSER_PERFORMANCE_MANAGER_MECHANISMS_WORKING_SET_TRIMMER_CHROMEOS_H_
