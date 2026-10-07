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

#include <gtest/gtest.h>
#include <limits>

#include <stout/gtest.hpp>

#include "master/unknown_task_kill.hpp"

namespace mesos {
namespace internal {
namespace tests {

class UnknownTaskKillPolicyTest : public ::testing::Test
{
protected:
  void SetUp() override
  {
    now = process::Time::create(1000).get();
    object.values["framework_id"] = "framework";
    object.values["task_id"] = "old-task";
    object.values["agent_id"] = "agent";
    object.values["expires_at"] = (now + Minutes(4)).secs();
  }

  JSON::Object object;
  process::Time now;
};


TEST_F(UnknownTaskKillPolicyTest, StrictBoundedTarget)
{
  EXPECT_SOME(master::UnknownTaskKillTarget::create(object, now));
  JSON::Object invalid = object;
  invalid.values.erase("expires_at");
  EXPECT_ERROR(master::UnknownTaskKillTarget::create(invalid, now));
  invalid = object;
  invalid.values["targets"] = JSON::Array();
  EXPECT_ERROR(master::UnknownTaskKillTarget::create(invalid, now));
  invalid = object;
  invalid.values["task_id"] = std::string(513, 'x');
  EXPECT_ERROR(master::UnknownTaskKillTarget::create(invalid, now));
  invalid = object;
  invalid.values["expires_at"] = (now + Minutes(6)).secs();
  EXPECT_ERROR(master::UnknownTaskKillTarget::create(invalid, now));
  invalid.values["expires_at"] = now.secs();
  EXPECT_ERROR(master::UnknownTaskKillTarget::create(invalid, now));
}


TEST_F(UnknownTaskKillPolicyTest, ExactOwnershipAndOneShot)
{
  Try<master::UnknownTaskKillTarget> target =
    master::UnknownTaskKillTarget::create(object, now);
  ASSERT_SOME(target);
  process::UPID pid("agent@127.0.0.1:12345");
  target->observe(target->frameworkId, target->taskId, target->slaveId, pid, now);
  FrameworkID otherFramework;
  otherFramework.set_value("other-framework");
  SlaveID otherAgent;
  otherAgent.set_value("other-agent");
  TaskID replacement;
  replacement.set_value("replacement");

  EXPECT_FALSE(target->consume(otherFramework, target->taskId, None(), pid, now));
  EXPECT_FALSE(target->consume(target->frameworkId, replacement, None(), pid, now));
  EXPECT_FALSE(target->consume(target->frameworkId, target->taskId, otherAgent, pid, now));
  EXPECT_TRUE(target->consume(target->frameworkId, target->taskId, None(), pid, now));
  target->observe(target->frameworkId, target->taskId, target->slaveId, pid, now);
  EXPECT_FALSE(target->consume(target->frameworkId, target->taskId, None(), pid, now));
}


TEST_F(UnknownTaskKillPolicyTest, StaleEvidenceAndAgentReplacement)
{
  Try<master::UnknownTaskKillTarget> target =
    master::UnknownTaskKillTarget::create(object, now);
  ASSERT_SOME(target);
  process::UPID pid("agent@127.0.0.1:12345");
  process::UPID replacement("agent@127.0.0.1:12346");
  target->observe(target->frameworkId, target->taskId, target->slaveId, pid, now);
  EXPECT_FALSE(target->consume(target->frameworkId, target->taskId, None(), replacement, now));
  EXPECT_FALSE(target->consume(target->frameworkId, target->taskId, None(), pid, now + Seconds(31)));
  target->forgetAgent();
  EXPECT_FALSE(target->consume(target->frameworkId, target->taskId, None(), pid, now));
  target->observe(target->frameworkId, target->taskId, target->slaveId, replacement, now);
  EXPECT_TRUE(target->consume(target->frameworkId, target->taskId, None(), replacement, now));
}


TEST_F(UnknownTaskKillPolicyTest, ProbeNonceDeadlineAndReregistration)
{
  Try<master::UnknownTaskKillTarget> target =
    master::UnknownTaskKillTarget::create(object, now);
  ASSERT_SOME(target);
  process::UPID pid("agent@127.0.0.1:12345");
  process::UPID replacement("agent@127.0.0.1:12346");
  Option<std::string> nonce = target->probe(
      target->frameworkId, target->taskId, None(), pid, now);
  ASSERT_SOME(nonce);
  EXPECT_NONE(target->probe(target->frameworkId, target->taskId, None(), pid, now));
  EXPECT_FALSE(target->probeResponse("wrong-nonce", pid, now));
  EXPECT_FALSE(target->probeResponse(nonce.get(), replacement, now));
  EXPECT_FALSE(target->probeResponse(nonce.get(), pid, now + Seconds(6)));
  target->forgetAgent();
  EXPECT_FALSE(target->probeResponse(nonce.get(), pid, now));
  EXPECT_NONE(target->probe(target->frameworkId, target->taskId, None(), pid, now));
}


TEST_F(UnknownTaskKillPolicyTest, RemovalOrRegistrationCannotRearm)
{
  Try<master::UnknownTaskKillTarget> target =
    master::UnknownTaskKillTarget::create(object, now);
  ASSERT_SOME(target);
  process::UPID pid("agent@127.0.0.1:12345");
  target->observe(target->frameworkId, target->taskId, target->slaveId, pid, now);
  target->invalidate();
  target->observe(target->frameworkId, target->taskId, target->slaveId, pid, now);
  EXPECT_FALSE(target->consume(target->frameworkId, target->taskId, None(), pid, now));
  EXPECT_NONE(target->probe(target->frameworkId, target->taskId, None(), pid, now));
}


TEST_F(UnknownTaskKillPolicyTest, ProbeResponseIsReadOnlyAndOneShot)
{
  Try<master::UnknownTaskKillTarget> target =
    master::UnknownTaskKillTarget::create(object, now);
  ASSERT_SOME(target);
  process::UPID pid("agent@127.0.0.1:12345");
  Option<std::string> nonce = target->probe(
      target->frameworkId, target->taskId, None(), pid, now);
  ASSERT_SOME(nonce);
  EXPECT_TRUE(target->probeResponse(nonce.get(), pid, now + Seconds(1)));
  EXPECT_FALSE(target->probeResponse(nonce.get(), pid, now + Seconds(1)));
  EXPECT_FALSE(target->consume(target->frameworkId, target->taskId, None(), pid, now));
  target->observe(target->frameworkId, target->taskId, target->slaveId, pid, now);
  EXPECT_TRUE(target->consume(target->frameworkId, target->taskId, None(), pid, now));
}


TEST_F(UnknownTaskKillPolicyTest, AbsoluteExpiryCannotBeRefreshed)
{
  Try<master::UnknownTaskKillTarget> target =
    master::UnknownTaskKillTarget::create(object, now);
  ASSERT_SOME(target);
  process::UPID pid("agent@127.0.0.1:12345");
  target->observe(target->frameworkId, target->taskId, target->slaveId, pid,
                  now + Minutes(4) - Seconds(1));
  EXPECT_FALSE(target->consume(target->frameworkId, target->taskId, None(), pid,
                               now + Minutes(4)));
  target->observe(target->frameworkId, target->taskId, target->slaveId, pid,
                  now + Minutes(4));
  EXPECT_NONE(target->probe(target->frameworkId, target->taskId, None(), pid,
                            now + Minutes(4)));
}


TEST_F(UnknownTaskKillPolicyTest, UnapprovedChurnCannotOverwriteEvidence)
{
  Try<master::UnknownTaskKillTarget> target =
    master::UnknownTaskKillTarget::create(object, now);
  ASSERT_SOME(target);
  process::UPID pid("agent@127.0.0.1:12345");
  process::UPID otherPid("agent@127.0.0.1:12346");
  target->observe(target->frameworkId, target->taskId, target->slaveId, pid, now);
  for (size_t i = 0; i < 10000; ++i) {
    TaskID unapproved;
    unapproved.set_value(std::to_string(i));
    target->observe(target->frameworkId, unapproved, target->slaveId, otherPid, now);
  }
  EXPECT_TRUE(target->consume(target->frameworkId, target->taskId, None(), pid, now));
}


TEST_F(UnknownTaskKillPolicyTest, WrongAgentCannotSpendProbe)
{
  Try<master::UnknownTaskKillTarget> target =
    master::UnknownTaskKillTarget::create(object, now);
  ASSERT_SOME(target);
  process::UPID pid("agent@127.0.0.1:12345");
  SlaveID wrong;
  wrong.set_value("another-agent");
  EXPECT_NONE(target->probe(target->frameworkId, target->taskId, wrong, pid, now));
  EXPECT_SOME(target->probe(target->frameworkId, target->taskId, None(), pid, now));
}


TEST_F(UnknownTaskKillPolicyTest, MalformedApprovalIsRejected)
{
  object.values["expires_at"] = "later";
  EXPECT_ERROR(master::UnknownTaskKillTarget::create(object, now));
  object.values["expires_at"] = std::numeric_limits<double>::quiet_NaN();
  EXPECT_ERROR(master::UnknownTaskKillTarget::create(object, now));
  object.values["expires_at"] = (now + Minutes(4)).secs();
  object.values["framework_id"] = "";
  EXPECT_ERROR(master::UnknownTaskKillTarget::create(object, now));
}

TEST_F(UnknownTaskKillPolicyTest, IssuedProbeIdentitySurvivesInvalidation)
{
  process::UPID pid("agent@127.0.0.1:12345");
  for (const std::string& reason : {"reply", "registration", "expiry"}) {
    Try<master::UnknownTaskKillTarget> target =
      master::UnknownTaskKillTarget::create(object, now);
    ASSERT_SOME(target);
    Option<std::string> nonce = target->probe(
        target->frameworkId, target->taskId, None(), pid, now);
    ASSERT_SOME(nonce);
    if (reason == "reply") {
      EXPECT_TRUE(target->probeResponse(nonce.get(), pid, now + Seconds(1)));
    } else if (reason == "registration") {
      target->forgetAgent();
    } else {
      target->invalidate();
    }
    EXPECT_TRUE(target->recognizesProbe(nonce.get()));
    EXPECT_FALSE(target->recognizesProbe("another-nonce"));
    EXPECT_FALSE(target->probeResponse(nonce.get(), pid, now + Minutes(4)));
    EXPECT_NONE(target->probe(target->frameworkId, target->taskId, None(), pid, now));
  }
}


TEST_F(UnknownTaskKillPolicyTest, ReportAgeIsNotRefreshedByReception)
{
  Try<master::UnknownTaskKillTarget> target =
    master::UnknownTaskKillTarget::create(object, now);
  ASSERT_SOME(target);
  process::UPID pid("agent@127.0.0.1:12345");
  target->observe(target->frameworkId, target->taskId, target->slaveId, pid, now);
  EXPECT_FALSE(target->consume(
      target->frameworkId, target->taskId, None(), pid, now + Seconds(31)));
}


TEST_F(UnknownTaskKillPolicyTest, ProbeAgeStartsAtRequest)
{
  Try<master::UnknownTaskKillTarget> target =
    master::UnknownTaskKillTarget::create(object, now);
  ASSERT_SOME(target);
  process::UPID pid("agent@127.0.0.1:12345");
  Option<std::string> nonce = target->probe(
      target->frameworkId, target->taskId, None(), pid, now);
  ASSERT_SOME(nonce);
  Option<process::Time> requestedAt = target->probeTime();
  ASSERT_SOME(requestedAt);
  EXPECT_TRUE(target->probeResponse(nonce.get(), pid, now + Seconds(4)));
  target->observe(
      target->frameworkId, target->taskId, target->slaveId, pid, requestedAt.get());
  EXPECT_FALSE(target->consume(
      target->frameworkId, target->taskId, None(), pid, now + Seconds(31)));
  EXPECT_FALSE(target->finishProbeTimeout(nonce.get()));
}


TEST_F(UnknownTaskKillPolicyTest, TimeoutIsBoundedAndDoesNotRearm)
{
  Try<master::UnknownTaskKillTarget> target =
    master::UnknownTaskKillTarget::create(object, now);
  ASSERT_SOME(target);
  process::UPID pid("agent@127.0.0.1:12345");
  Option<std::string> nonce = target->probe(
      target->frameworkId, target->taskId, None(), pid, now);
  ASSERT_SOME(nonce);
  target->invalidate();
  EXPECT_FALSE(target->finishProbeTimeout("another-nonce"));
  EXPECT_TRUE(target->finishProbeTimeout(nonce.get()));
  EXPECT_FALSE(target->finishProbeTimeout(nonce.get()));
  EXPECT_TRUE(target->recognizesProbe(nonce.get()));
  EXPECT_FALSE(target->probeResponse(nonce.get(), pid, now + Seconds(6)));
  EXPECT_NONE(target->probe(target->frameworkId, target->taskId, None(), pid, now));
  EXPECT_FALSE(target->consume(target->frameworkId, target->taskId, None(), pid, now));
}

} // namespace tests {
} // namespace internal {
} // namespace mesos {
