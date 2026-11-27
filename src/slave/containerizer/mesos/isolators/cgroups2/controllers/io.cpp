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

#include <limits>

#include <glog/logging.h>

#include <process/id.hpp>

#include <stout/foreach.hpp>

#include "linux/cgroups2.hpp"

#include "slave/containerizer/mesos/isolators/cgroups2/controllers/io.hpp"
#include "slave/containerizer/mesos/isolators/cgroups2/constants.hpp"

using process::Failure;
using process::Future;
using process::Owned;

using std::string;
using std::vector;

namespace mesos {
namespace internal {
namespace slave {

Try<Owned<ControllerProcess>> IoControllerProcess::create(const Flags& flags)
{
  return Owned<ControllerProcess>(new IoControllerProcess(flags));
}


IoControllerProcess::IoControllerProcess(const Flags& _flags)
  : ProcessBase(process::ID::generate("cgroups-v2-io-controller")),
    ControllerProcess(_flags) {}


string IoControllerProcess::name() const
{
  return CGROUPS2_CONTROLLER_IO_NAME;
}


Future<ResourceStatistics> IoControllerProcess::usage(
    const ContainerID& _containerId,
    const string& cgroup)
{
  Try<vector<cgroups2::io::DeviceStats>> stats = cgroups2::io::stats(cgroup);
  if (stats.isError()) {
    return Failure(
        "Failed to get IO stats for '" + cgroup + "': " + stats.error());
  }

  ResourceStatistics result;
  populateStatistics(*stats, &result);
  return result;
}


void IoControllerProcess::populateStatistics(
    const vector<cgroups2::io::DeviceStats>& stats,
    ResourceStatistics* result)
{
  CHECK_NOTNULL(result);

  if (stats.empty()) {
    return;
  }

  auto saturatingAdd = [](uint64_t a, uint64_t b) -> uint64_t {
    return (a > std::numeric_limits<uint64_t>::max() - b)
      ? std::numeric_limits<uint64_t>::max()
      : a + b;
  };

  auto populateThrottling = [&saturatingAdd](
      CgroupInfo::Blkio::Throttling::Statistics* target,
      uint64_t rbytes, uint64_t wbytes, uint64_t dbytes,
      uint64_t rios, uint64_t wios, uint64_t dios,
      bool totalOnly) {
    const uint64_t totalBytes =
      saturatingAdd(saturatingAdd(rbytes, wbytes), dbytes);
    const uint64_t totalOps =
      saturatingAdd(saturatingAdd(rios, wios), dios);

    auto addOp = [target](
        CgroupInfo::Blkio::Operation op, uint64_t bytes, uint64_t ops) {
      CgroupInfo::Blkio::Value* bytesVal = target->add_io_service_bytes();
      bytesVal->set_op(op);
      bytesVal->set_value(bytes);

      CgroupInfo::Blkio::Value* opsVal = target->add_io_serviced();
      opsVal->set_op(op);
      opsVal->set_value(ops);
    };

    if (totalOnly) {
      addOp(CgroupInfo::Blkio::TOTAL, totalBytes, totalOps);
      return;
    }

    addOp(CgroupInfo::Blkio::READ, rbytes, rios);
    addOp(CgroupInfo::Blkio::WRITE, wbytes, wios);
    addOp(CgroupInfo::Blkio::DISCARD, dbytes, dios);
    addOp(CgroupInfo::Blkio::TOTAL, totalBytes, totalOps);
  };

  CgroupInfo::Blkio::Statistics* blkio = result->mutable_blkio_statistics();

  uint64_t totalRbytes = 0;
  uint64_t totalWbytes = 0;
  uint64_t totalDbytes = 0;
  uint64_t totalRios = 0;
  uint64_t totalWios = 0;
  uint64_t totalDios = 0;

  foreach (const cgroups2::io::DeviceStats& ds, stats) {
    CgroupInfo::Blkio::Throttling::Statistics* entry = blkio->add_throttling();
    entry->mutable_device()->set_major_number(ds.device.getMajor());
    entry->mutable_device()->set_minor_number(ds.device.getMinor());

    populateThrottling(
        entry,
        ds.rbytes, ds.wbytes, ds.dbytes,
        ds.rios, ds.wios, ds.dios,
        false);

    totalRbytes = saturatingAdd(totalRbytes, ds.rbytes);
    totalWbytes = saturatingAdd(totalWbytes, ds.wbytes);
    totalDbytes = saturatingAdd(totalDbytes, ds.dbytes);
    totalRios = saturatingAdd(totalRios, ds.rios);
    totalWios = saturatingAdd(totalWios, ds.wios);
    totalDios = saturatingAdd(totalDios, ds.dios);
  }

  populateThrottling(
      blkio->add_throttling(),
      totalRbytes, totalWbytes, totalDbytes,
      totalRios, totalWios, totalDios,
      true);
}


} // namespace slave {
} // namespace internal {
} // namespace mesos {
