// Licensed to the Apache Software Foundation (ASF) under one
// or more contributor license agreements.  See the NOTICE file
// distributed with this work for additional information
// regarding copyright ownership.  The ASF licenses this file
// to you under the Apache License, Version 2.0 (the
// "License"); you may not use this file except in compliance
// with the License.  You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#ifndef __IO_HPP__
#define __IO_HPP__

#include <string>
#include <vector>

#include "linux/cgroups2.hpp"
#include "slave/containerizer/mesos/isolators/cgroups2/controller.hpp"

namespace mesos {
namespace internal {
namespace slave {

class IoControllerProcess : public ControllerProcess
{
public:
  static Try<process::Owned<ControllerProcess>> create(
      const Flags& flags);

  ~IoControllerProcess() override = default;

  std::string name() const override;

  process::Future<ResourceStatistics> usage(
      const ContainerID& containerId,
      const std::string& cgroup) override;

  // Populate `ResourceStatistics::blkio_statistics` from cgroups v2 `io.stat`
  // per-device stats.
  static void populateStatistics(
      const std::vector<cgroups2::io::DeviceStats>& stats,
      ResourceStatistics* result);

private:
  IoControllerProcess(const Flags& flags);
};

} // namespace slave {
} // namespace internal {
} // namespace mesos {

#endif // __IO_HPP__
