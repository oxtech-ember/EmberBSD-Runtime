// SPDX-License-Identifier: BSD-2-Clause
// Copyright (c) 2026 EmberBSD contributors.
//
// What the runtime needs from the kernel driver.  The tests replace it.

#ifndef IVPURT_DEVICE_HPP_
#define IVPURT_DEVICE_HPP_

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "ivpurt.h"

namespace ivpurt_detail {

struct Error : std::runtime_error {
	int code;
	Error(int c, const std::string &what) : std::runtime_error(what), code(c) {}
};

// Where the NPU must be able to reach a buffer, and how the CPU maps it.
enum class Memory {
	command,	// command buffer: cached
	code,		// sections with instructions: write-combined, low range
	shave,		// sections of the SHAVE processors
	data,		// other sections and the parsed inference
	tensor,		// inputs and outputs: cached
};

struct Buffer {
	uint32_t handle;
	uint64_t address;	// NPU virtual address
	size_t size;		// allocated, not less than requested
	uint8_t *map;
};

struct DeviceInfo {
	uint16_t id;
	uint16_t revision;
	uint32_t tiles;
	uint32_t inference_version;	// major << 16 | minor
};

class Device {
public:
	virtual ~Device() = default;
	virtual DeviceInfo info() = 0;
	virtual Buffer create(size_t size, Memory) = 0;
	virtual void destroy(const Buffer &) noexcept = 0;
	virtual uint64_t inferenceId() = 0;
	// The first handle is the command buffer.
	virtual void submit(const std::vector<uint32_t> &handles,
	    uint32_t commands_offset) = 0;
	// Return the job status.  Throw ETIMEDOUT if the job did not finish.
	virtual uint32_t wait(uint32_t handle, unsigned timeout_ms) = 0;
};

std::unique_ptr<Device> openDevice(const char *path);

// ivpurt_open() with a device of the caller.
int open(std::unique_ptr<Device>, const char *blob, struct ivpurt **,
    char *err, size_t errlen);

}  // namespace ivpurt_detail

#endif /* !IVPURT_DEVICE_HPP_ */
