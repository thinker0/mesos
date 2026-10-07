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

#ifndef __MASTER_UNKNOWN_TASK_KILL_HPP__
#define __MASTER_UNKNOWN_TASK_KILL_HPP__

#include <cmath>
#include <string>

#include <mesos/mesos.hpp>
#include <mesos/type_utils.hpp>

#include <process/pid.hpp>
#include <process/time.hpp>

#include <stout/json.hpp>
#include <stout/option.hpp>
#include <stout/try.hpp>
#include <stout/uuid.hpp>

namespace mesos {
namespace internal {
namespace master {

// A single operator-approved target, not an inventory of unknown tasks.
class UnknownTaskKillTarget
{
public:
  static Try<UnknownTaskKillTarget> create(
      const JSON::Object& object,
      const process::Time& now)
  {
    if (object.values.size() != 4) {
      return Error("Expected exactly framework_id, task_id, agent_id, expires_at");
    }

    UnknownTaskKillTarget target;
    for (const std::string& key : {"framework_id", "task_id", "agent_id"}) {
      Result<JSON::String> value = object.find<JSON::String>(key);
      if (!value.isSome() || value->value.empty() || value->value.size() > 512) {
        return Error(key + " must be a nonempty string of at most 512 bytes");
      }

      if (key == "framework_id") {
        target.frameworkId.set_value(value->value);
      } else if (key == "task_id") {
        target.taskId.set_value(value->value);
      } else {
        target.slaveId.set_value(value->value);
      }
    }

    Result<JSON::Number> expiration = object.find<JSON::Number>("expires_at");
    if (!expiration.isSome() || !std::isfinite(expiration->as<double>())) {
      return Error("expires_at must be finite Unix epoch seconds");
    }

    Try<process::Time> expiresAt =
      process::Time::create(expiration->as<double>());
    if (expiresAt.isError() || expiresAt.get() <= now ||
        expiresAt.get() - now > Minutes(5)) {
      return Error("expires_at must be in the next five minutes");
    }

    target.expiresAt = expiresAt.get();
    return target;
  }

  bool matches(const FrameworkID& framework, const TaskID& task) const
  {
    return framework == frameworkId && task == taskId;
  }

  void observe(
      const FrameworkID& framework,
      const TaskID& task,
      const SlaveID& slave,
      const process::UPID& pid,
      const process::Time& now)
  {
    if (!spent && now < expiresAt && matches(framework, task) &&
        slave == slaveId) {
      agentPid = pid;
      observedAt = now;
    }
  }

  bool consume(
      const FrameworkID& framework,
      const TaskID& task,
      const Option<SlaveID>& requestedSlave,
      const process::UPID& currentAgentPid,
      const process::Time& now)
  {
    if (spent || now >= expiresAt || !matches(framework, task) ||
        (requestedSlave.isSome() && requestedSlave.get() != slaveId) ||
        agentPid.isNone() || agentPid.get() != currentAgentPid ||
        observedAt.isNone() || now < observedAt.get() ||
        now - observedAt.get() > Seconds(30)) {
      return false;
    }

    invalidate();
    return true;
  }

  Option<std::string> probe(
      const FrameworkID& framework,
      const TaskID& task,
      const Option<SlaveID>& requestedSlave,
      const process::UPID& pid,
      const process::Time& now)
  {
    if (spent || probed || now >= expiresAt || !matches(framework, task) ||
        (requestedSlave.isSome() && requestedSlave.get() != slaveId)) {
      return None();
    }

    probed = true;
    probeUuid = id::UUID::random().toBytes();
    issuedProbeUuid = probeUuid;
    awaitingProbeSnapshot = true;
    probePid = pid;
    probeRequestedAt = now;
    return probeUuid;
  }

  bool recognizesProbe(const std::string& uuid) const
  {
    return issuedProbeUuid.isSome() && issuedProbeUuid.get() == uuid;
  }

  Option<process::Time> probeTime() const
  {
    return probeRequestedAt;
  }

  bool finishProbeTimeout(const std::string& uuid)
  {
    if (!awaitingProbeSnapshot || !recognizesProbe(uuid)) {
      return false;
    }

    awaitingProbeSnapshot = false;
    forgetAgent();
    return true;
  }

  bool probeResponse(
      const std::string& uuid,
      const process::UPID& pid,
      const process::Time& now)
  {
    if (spent || now >= expiresAt || probeUuid.isNone() ||
        probeUuid.get() != uuid || probePid.isNone() || probePid.get() != pid ||
        probeRequestedAt.isNone() || now < probeRequestedAt.get() ||
        now - probeRequestedAt.get() > Seconds(5)) {
      return false;
    }

    awaitingProbeSnapshot = false;
    probeUuid = None();
    probePid = None();
    probeRequestedAt = None();
    return true;
  }

  void forgetAgent()
  {
    agentPid = None();
    observedAt = None();
    probeUuid = None();
    probePid = None();
    probeRequestedAt = None();
  }

  void invalidate()
  {
    spent = true;
    forgetAgent();
  }

  FrameworkID frameworkId;
  TaskID taskId;
  SlaveID slaveId;
  process::Time expiresAt;

private:
  bool spent = false;
  bool probed = false;
  bool awaitingProbeSnapshot = false;
  // One fixed-size tombstone survives expiration to discard delayed snapshots.
  Option<std::string> issuedProbeUuid;
  Option<process::UPID> agentPid;
  Option<process::Time> observedAt;
  Option<std::string> probeUuid;
  Option<process::UPID> probePid;
  Option<process::Time> probeRequestedAt;
};

} // namespace master {
} // namespace internal {
} // namespace mesos {

#endif // __MASTER_UNKNOWN_TASK_KILL_HPP__
