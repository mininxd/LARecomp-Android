#!/usr/bin/env python3
"""Compile and exercise the SDK's deferred Vulkan commands without a GPU.

Usage: CXX=clang++-19 python3 tools/tests/deferred_timestamps.py /path/to/rexglue-sdk
Requires a C++20 compiler, pthreads, and system Vulkan headers (libvulkan-dev).
Only SDK dependencies are mocked; its deferred command header and implementation
are compiled directly. No Vulkan loader is linked or Vulkan device created.
"""

import argparse
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import tempfile


HARNESS = r"""
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <thread>
#include <type_traits>
#include <vector>

#include <rex/graphics/vulkan/command_processor.h>
#include <rex/graphics/vulkan/deferred_command_buffer.h>

using rex::graphics::vulkan::DeferredCommandBuffer;
using rex::graphics::vulkan::VulkanCommandProcessor;
using rex::ui::vulkan::VulkanDevice;
using Payload = std::array<uint8_t, 19>;

void Check(bool condition, const char* expression, int line) {
  if (!condition) {
    std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
    std::exit(1);
  }
}
#define CHECK(expression) Check(bool(expression), #expression, __LINE__)

template <typename T>
T Handle(uintptr_t value) {
  if constexpr (std::is_pointer_v<T>) {
    return reinterpret_cast<T>(value);
  } else {
    return static_cast<T>(value);
  }
}

const auto kCommandBuffer = Handle<VkCommandBuffer>(0x1234);
const auto kWorkerBuffer = Handle<VkCommandBuffer>(0x5678);
const auto kPoolA = Handle<VkQueryPool>(0xABC0);
const auto kPoolB = Handle<VkQueryPool>(0xDEF0);

struct Event {
  char kind;
  VkCommandBuffer command_buffer;
  VkPipelineStageFlagBits stage{};
  VkQueryPool pool{};
  uint32_t query = 0;
  uint32_t count = 0;
  Payload payload{};
  bool operator==(const Event&) const = default;
};

std::vector<Event> events;
thread_local std::vector<Event>* event_sink = &events;

// The recording thread changes only the new stream while replay is held inside
// its first timestamp function. Events are written only by the replay thread.
struct ReplayGate {
  std::promise<void> entered;
  std::shared_future<void> resume;
  bool paused = false;
};
thread_local ReplayGate* replay_gate = nullptr;

void Timestamp(char kind, VkCommandBuffer command_buffer, VkPipelineStageFlagBits stage,
               VkQueryPool pool, uint32_t query) {
  event_sink->push_back({kind, command_buffer, stage, pool, query});
  if (replay_gate && !replay_gate->paused) {
    replay_gate->paused = true;
    replay_gate->entered.set_value();
    replay_gate->resume.wait();
  }
}

VKAPI_ATTR void VKAPI_CALL TimestampA(VkCommandBuffer command_buffer,
                                     VkPipelineStageFlagBits stage, VkQueryPool pool,
                                     uint32_t query) {
  Timestamp('A', command_buffer, stage, pool, query);
}

VKAPI_ATTR void VKAPI_CALL TimestampB(VkCommandBuffer command_buffer,
                                     VkPipelineStageFlagBits stage, VkQueryPool pool,
                                     uint32_t query) {
  Timestamp('B', command_buffer, stage, pool, query);
}

VKAPI_ATTR void VKAPI_CALL ResetQueryPool(VkCommandBuffer command_buffer, VkQueryPool pool,
                                        uint32_t first_query, uint32_t query_count) {
  event_sink->push_back({'R', command_buffer, {}, pool, first_query, query_count});
}

void ExternalCallback(VkCommandBuffer command_buffer, const void* data) {
  Event event{'E', command_buffer};
  std::memcpy(event.payload.data(), data, event.payload.size());
  event_sink->push_back(event);
}

void ExpectEvents(const std::vector<Event>& expected, const char* scenario,
                  std::vector<Event>& actual = events) {
  if (actual != expected) {
    std::fprintf(stderr, "FAIL %s: expected %zu events, got %zu\n", scenario,
                 expected.size(), actual.size());
    for (size_t i = 0; i < actual.size() && i < expected.size(); ++i) {
      if (!(actual[i] == expected[i])) {
        std::fprintf(stderr, "  event %zu: expected %c query=%u count=%u, got %c "
                             "query=%u count=%u (all fields compared)\n",
                     i, expected[i].kind, expected[i].query, expected[i].count,
                     actual[i].kind, actual[i].query, actual[i].count);
        break;
      }
    }
    std::exit(1);
  }
  actual.clear();
}

void TestTypedTimestamps(const VulkanCommandProcessor& processor) {
  DeferredCommandBuffer commands(processor, 0);
  CHECK(!commands.has_external_callback());
  commands.CmdVkResetQueryPool(kPoolA, 5, 2);
  PFN_vkCmdWriteTimestamp function = TimestampA;
  auto stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
  auto pool = kPoolA;
  uint32_t query = 5;
  commands.CmdVkWriteTimestamp(function, stage, pool, query);
  function = TimestampB;
  stage = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
  pool = kPoolB;
  query = 0x80000017;
  commands.CmdVkResetQueryPool(pool, query, 1);
  commands.CmdVkWriteTimestamp(function, stage, pool, query);
  CHECK(events.empty());
  CHECK(!commands.has_external_callback());
  commands.Execute(kCommandBuffer);
  ExpectEvents({{'R', kCommandBuffer, {}, kPoolA, 5, 2},
                {'A', kCommandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, kPoolA, 5},
                {'R', kCommandBuffer, {}, kPoolB, 0x80000017, 1},
                {'B', kCommandBuffer, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, kPoolB,
                 0x80000017}},
               "timestamp function, arguments, and reset ordering");
  CHECK(!commands.has_external_callback());
}

void TestTakenStreams(const VulkanCommandProcessor& processor) {
  DeferredCommandBuffer commands(processor, 0);
  commands.CmdVkResetQueryPool(kPoolA, 1, 2);
  commands.CmdVkWriteTimestamp(TimestampA, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, kPoolA, 1);
  const size_t hoist_point = commands.CmdHoistPoint();
  commands.CmdVkWriteTimestamp(TimestampB, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, kPoolA, 2);
  commands.SetWritingHoisted(true);
  commands.CmdVkResetQueryPool(kPoolB, 13, 2);
  commands.CmdVkWriteTimestamp(TimestampA, VK_PIPELINE_STAGE_TRANSFER_BIT, kPoolB, 14);
  commands.ExtendHoistPoint(hoist_point);
  CHECK(!commands.has_external_callback());

  std::vector<uintmax_t> stream;
  std::vector<uintmax_t> hoisted_stream;
  commands.TakeStreams(stream, hoisted_stream);
  CHECK(!stream.empty() && !hoisted_stream.empty());
  CHECK(commands.CommandStreamSizeElements() == 0);
  CHECK(commands.hoisted_stream_size() == 0);
  CHECK(commands.IsWritingCommandStream());
  CHECK(!commands.has_external_callback());
  const auto saved_stream = stream;
  const auto saved_hoisted_stream = hoisted_stream;

  std::promise<void> resume;
  ReplayGate gate{{}, resume.get_future().share()};
  auto entered = gate.entered.get_future();
  std::thread worker([&] {
    replay_gate = &gate;
    commands.ExecuteStream(kWorkerBuffer, stream, hoisted_stream);
  });
  const bool replay_entered =
      entered.wait_for(std::chrono::seconds(10)) == std::future_status::ready;
  if (replay_entered) {
    const size_t new_hoist_point = commands.CmdHoistPoint();
    for (uint32_t i = 0; i < 1024; ++i) {
      commands.CmdVkWriteTimestamp(TimestampB, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                   kPoolB, 100 + i);
    }
    commands.SetWritingHoisted(true);
    commands.CmdVkResetQueryPool(kPoolB, 100, 1024);
    commands.CmdVkWriteTimestamp(TimestampA, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, kPoolB, 99);
    commands.ExtendHoistPoint(new_hoist_point);
  }
  resume.set_value();
  worker.join();
  CHECK(replay_entered);
  CHECK(stream == saved_stream);
  CHECK(hoisted_stream == saved_hoisted_stream);
  CHECK(!commands.has_external_callback());
  ExpectEvents({{'R', kWorkerBuffer, {}, kPoolA, 1, 2},
                {'A', kWorkerBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, kPoolA, 1},
                {'R', kWorkerBuffer, {}, kPoolB, 13, 2},
                {'A', kWorkerBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, kPoolB, 14},
                {'B', kWorkerBuffer, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, kPoolA, 2}},
               "taken streams and hoisted timestamp ordering");

  std::vector<Event> expected = {
      {'R', kCommandBuffer, {}, kPoolB, 100, 1024},
      {'A', kCommandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, kPoolB, 99}};
  for (uint32_t i = 0; i < 1024; ++i) {
    expected.push_back({'B', kCommandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                        kPoolB, 100 + i});
  }
  commands.Execute(kCommandBuffer);
  ExpectEvents(expected, "new recording survives replay of taken streams");
}

void TestParallelTakenStreams(const VulkanCommandProcessor& processor) {
  DeferredCommandBuffer commands(processor, 0);
  std::vector<uintmax_t> stream_a, hoisted_a, stream_b, hoisted_b;
  const size_t point = commands.CmdHoistPoint();
  commands.CmdVkWriteTimestamp(TimestampA, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, kPoolA, 3);
  commands.SetWritingHoisted(true);
  commands.CmdVkResetQueryPool(kPoolA, 3, 1);
  commands.ExtendHoistPoint(point);
  commands.TakeStreams(stream_a, hoisted_a);
  commands.CmdVkResetQueryPool(kPoolB, 9, 2);
  commands.CmdVkWriteTimestamp(TimestampB, VK_PIPELINE_STAGE_TRANSFER_BIT, kPoolB, 9);
  commands.CmdVkWriteTimestamp(TimestampA, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, kPoolB, 10);
  commands.TakeStreams(stream_b, hoisted_b);

  const auto second_buffer = Handle<VkCommandBuffer>(0x9ABC);
  std::vector<Event> result_a, result_b;
  std::promise<void> resume;
  const auto resume_both = resume.get_future().share();
  ReplayGate gate_a{{}, resume_both}, gate_b{{}, resume_both};
  auto entered_a = gate_a.entered.get_future();
  auto entered_b = gate_b.entered.get_future();
  std::thread worker_a([&] {
    event_sink = &result_a;
    replay_gate = &gate_a;
    commands.ExecuteStream(kWorkerBuffer, stream_a, hoisted_a);
  });
  std::thread worker_b([&] {
    event_sink = &result_b;
    replay_gate = &gate_b;
    commands.ExecuteStream(second_buffer, stream_b, hoisted_b);
  });
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  const bool both_entered = entered_a.wait_until(deadline) == std::future_status::ready &&
                            entered_b.wait_until(deadline) == std::future_status::ready;
  commands.CmdVkWriteTimestamp(TimestampB, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, kPoolA, 41);
  resume.set_value();
  worker_a.join();
  worker_b.join();
  CHECK(both_entered);
  CHECK(!commands.has_external_callback());
  ExpectEvents({{'R', kWorkerBuffer, {}, kPoolA, 3, 1},
                {'A', kWorkerBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, kPoolA, 3}},
               "first parallel stream uses its own buffer and hoisted commands", result_a);
  ExpectEvents({{'R', second_buffer, {}, kPoolB, 9, 2},
                {'B', second_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT, kPoolB, 9},
                {'A', second_buffer, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, kPoolB, 10}},
               "second parallel stream uses its own buffer and arguments", result_b);
  commands.Execute(kCommandBuffer);
  ExpectEvents({{'B', kCommandBuffer, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, kPoolA, 41}},
               "current recording survives two concurrent stream replays");
}

void TestExternalCallback(const VulkanCommandProcessor& processor) {
  DeferredCommandBuffer commands(processor, 0);
  Payload payload{};
  for (size_t i = 0; i < payload.size(); ++i) {
    payload[i] = uint8_t(i * 11 + 3);
  }
  Event expected_external{'E', kCommandBuffer};
  expected_external.payload = payload;
  commands.CmdExternalCallback(ExternalCallback, payload.data(), payload.size());
  CHECK(commands.has_external_callback());
  payload.fill(0xEE);
  commands.CmdVkWriteTimestamp(TimestampB, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, kPoolA, 31);
  CHECK(commands.has_external_callback());
  CHECK(events.empty());
  commands.Execute(kCommandBuffer);
  ExpectEvents({expected_external,
                {'B', kCommandBuffer, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, kPoolA, 31}},
               "external callback retains copied odd-size payload");

  std::vector<uintmax_t> stream;
  std::vector<uintmax_t> hoisted_stream;
  commands.TakeStreams(stream, hoisted_stream);
  CHECK(!commands.has_external_callback());
  commands.ExecuteStream(kCommandBuffer, stream, hoisted_stream);
  ExpectEvents({expected_external,
                {'B', kCommandBuffer, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, kPoolA, 31}},
               "external callback also survives stream transfer");
}

void TestReset(const VulkanCommandProcessor& processor) {
  DeferredCommandBuffer commands(processor, 0);
  const Payload payload{};
  const size_t hoist_point = commands.CmdHoistPoint();
  commands.CmdExternalCallback(ExternalCallback, payload.data(), payload.size());
  commands.SetWritingHoisted(true);
  commands.CmdVkWriteTimestamp(TimestampA, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, kPoolA, 20);
  commands.ExtendHoistPoint(hoist_point);
  CHECK(commands.has_external_callback());
  commands.Reset();
  CHECK(!commands.has_external_callback());
  CHECK(commands.IsWritingCommandStream());
  CHECK(commands.CommandStreamSizeElements() == 0);
  CHECK(commands.hoisted_stream_size() == 0);
  commands.Execute(kCommandBuffer);
  ExpectEvents({}, "Reset discards main and hoisted commands");
  commands.CmdVkWriteTimestamp(TimestampA, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, kPoolB, 21);
  CHECK(!commands.has_external_callback());
  commands.Execute(kCommandBuffer);
  ExpectEvents({{'A', kCommandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, kPoolB, 21}},
               "Reset permits a fresh timestamp-only recording");
}

int main() {
  VulkanDevice device;
  device.functions().vkCmdResetQueryPool = ResetQueryPool;
  VulkanCommandProcessor processor(&device);
  TestTypedTimestamps(processor);
  TestTakenStreams(processor);
  TestParallelTakenStreams(processor);
  TestExternalCallback(processor);
  TestReset(processor);
  std::puts("PASS: typed timestamps, reset ordering, concurrent stream isolation, "
            "parallel replay, hoisting, external callback payload, and Reset");
}
"""


def mock_headers(source: str) -> dict[str, str]:
    # Keep dispatch declarations in step with the implementation under test.
    # Vulkan's real PFN types still type-check every compiled dispatch call.
    functions = sorted(set(re.findall(r"\bdfn\.(vkCmd\w+)", source)))
    if "vkCmdResetQueryPool" not in functions:
        raise ValueError("no vkCmdResetQueryPool dispatch found in SDK implementation")
    fields = "\n".join(f"    PFN_{name} {name} = nullptr;" for name in functions)
    return {
        "rex/assert.h": """#pragma once
#include <cassert>
#define assert_true(value) assert(value)
#define assert_null(value) assert((value) == nullptr)
#define assert_unhandled_case(value) assert(false && "Unhandled command")
""",
        "rex/math.h": """#pragma once
#include <cstddef>
namespace rex {
constexpr size_t align(size_t value, size_t alignment) {
  return (value + alignment - 1) & ~(alignment - 1);
}
}
""",
        "rex/dbg.h": "#pragma once\n",
        "rex/graphics/flags.h": "#pragma once\n#define XE_GPU_FINE_GRAINED_DRAW_SCOPES 0\n",
        "rex/ui/vulkan/api.h": "#pragma once\n#include <vulkan/vulkan.h>\n",
        "rex/graphics/vulkan/command_processor.h": f"""#pragma once
#include <rex/ui/vulkan/api.h>
namespace rex::ui::vulkan {{
class VulkanDevice {{
 public:
  struct Functions {{
{fields}
  }};
  Functions& functions() {{ return functions_; }}
  const Functions& functions() const {{ return functions_; }}
 private:
  Functions functions_;
}};
}}
namespace rex::graphics::vulkan {{
class VulkanCommandProcessor {{
 public:
  explicit VulkanCommandProcessor(ui::vulkan::VulkanDevice* device) : device_(device) {{}}
  const ui::vulkan::VulkanDevice* GetVulkanDevice() const {{ return device_; }}
 private:
  ui::vulkan::VulkanDevice* device_;
}};
}}
""",
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sdk_root", type=Path, help="SDK checkout with include/ and src/")
    args = parser.parse_args()
    sdk_root = args.sdk_root.resolve()
    source = sdk_root / "src/graphics/vulkan/deferred_command_buffer.cpp"
    header = sdk_root / "include/rex/graphics/vulkan/deferred_command_buffer.h"
    for path in (source, header):
        if not path.is_file():
            parser.error(f"SDK file not found: {path}")
    compiler = shlex.split(os.environ.get("CXX", ""))
    if not compiler:
        compiler = [shutil.which("clang++") or shutil.which("c++") or "c++"]
    with tempfile.TemporaryDirectory(prefix="mcla-deferred-timestamps-") as temporary:
        directory = Path(temporary)
        for name, text in mock_headers(source.read_text()).items():
            path = directory / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
        harness = directory / "deferred_timestamps.cpp"
        harness.write_text(HARNESS)
        executable = directory / "deferred_timestamps"
        command = compiler + [
            "-std=c++20",
            "-O2",
            "-Wall",
            "-Wextra",
            "-pthread",
            "-DVK_NO_PROTOTYPES",
            "-I",
            str(directory),
            "-I",
            str(sdk_root / "include"),
            str(source),
            str(harness),
            "-o",
            str(executable),
        ]
        print(f"Compiling SDK deferred commands with {shlex.join(compiler)}", flush=True)
        subprocess.run(command, check=True)
        subprocess.run([str(executable)], check=True, timeout=30)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
