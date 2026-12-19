// SPDX-License-Identifier: BSD-2-Clause
// Copyright (c) 2026 EmberBSD contributors.
//
// The device interface on /dev/ivpu0 of EmberBSD.

#include <sys/ioctl.h>
#include <sys/mman.h>

#include <cstring>
#include <ctime>

#include <fcntl.h>
#include <unistd.h>

#include <dev/pci/ivpu/ivpuio.h>

#include "ivpurt_device.hpp"

namespace ivpurt_detail {
namespace {

// Entry of the NNRT interface of the 37xx in the firmware version table.
constexpr uint32_t fw_inference_slot = 7;

class Ivpu : public Device {
public:
	explicit Ivpu(const char *path)
	    : fd_(::open(path, O_RDWR | O_CLOEXEC))
	{
		if (fd_ == -1)
			fail("open " + std::string(path));
	}
	~Ivpu() override { ::close(fd_); }

	DeviceInfo info() override
	{
		DeviceInfo i;

		i.id = param(IVPU_PARAM_DEVICE_ID, 0);
		i.revision = param(IVPU_PARAM_DEVICE_REVISION, 0);
		// The parameter has a bit for each disabled tile.
		i.tiles = __builtin_popcount(
		    ~static_cast<uint32_t>(param(IVPU_PARAM_TILE_CONFIG, 0)) &
		    0x3);
		i.inference_version =
		    param(IVPU_PARAM_FW_API_VERSION, fw_inference_slot);
		return i;
	}

	Buffer create(size_t size, Memory kind) override
	{
		struct ivpu_bo_create_args c {};
		struct ivpu_bo_info_args info {};

		c.size = size;
		c.flags = IVPU_BO_MAPPABLE;
		switch (kind) {
		case Memory::command:
			c.flags |= IVPU_BO_CACHED;
			break;
		case Memory::code:
			c.flags |= IVPU_BO_WC;
			break;
		case Memory::shave:
			c.flags |= IVPU_BO_WC | IVPU_BO_HIGH_MEM;
			break;
		case Memory::data:
			c.flags |= IVPU_BO_WC | IVPU_BO_DMA_MEM;
			break;
		case Memory::tensor:
			c.flags |= IVPU_BO_CACHED | IVPU_BO_DMA_MEM;
			break;
		}
		if (ioctl(fd_, IVPU_IOCTL_BO_CREATE, &c) == -1)
			fail("create buffer");
		info.handle = c.handle;
		void *map = MAP_FAILED;
		if (ioctl(fd_, IVPU_IOCTL_BO_INFO, &info) == 0)
			map = mmap(nullptr, info.size, PROT_READ | PROT_WRITE,
			    MAP_SHARED, fd_, info.mmap_offset);
		if (map == MAP_FAILED) {
			const int error = errno;
			release(c.handle);
			errno = error;
			fail("map buffer");
		}
		return Buffer{c.handle, c.vpu_addr,
		    static_cast<size_t>(info.size),
		    static_cast<uint8_t *>(map)};
	}

	void destroy(const Buffer &b) noexcept override
	{
		munmap(b.map, b.size);
		release(b.handle);
	}

	uint64_t inferenceId() override
	{
		return param(IVPU_PARAM_UNIQUE_INFERENCE_ID, 0);
	}

	void submit(const std::vector<uint32_t> &handles,
	    uint32_t commands_offset) override
	{
		struct ivpu_submit s {};

		s.buffers_ptr = reinterpret_cast<uintptr_t>(handles.data());
		s.buffer_count = handles.size();
		s.engine = IVPU_ENGINE_COMPUTE;
		s.commands_offset = commands_offset;
		if (ioctl(fd_, IVPU_IOCTL_SUBMIT, &s) == -1)
			fail("submit job");
	}

	uint32_t wait(uint32_t handle, unsigned timeout_ms) override
	{
		struct ivpu_bo_wait_args w {};
		struct timespec now;

		clock_gettime(CLOCK_MONOTONIC, &now);
		w.handle = handle;
		w.timeout_ns = now.tv_sec * INT64_C(1000000000) + now.tv_nsec +
		    timeout_ms * INT64_C(1000000);
		while (ioctl(fd_, IVPU_IOCTL_BO_WAIT, &w) == -1) {
			if (errno != EINTR)
				fail("wait for job");
		}
		return w.job_status;
	}

private:
	[[noreturn]] static void fail(const std::string &what)
	{
		const int error = errno;

		throw Error(error, what + ": " + std::strerror(error));
	}

	uint64_t param(uint32_t what, uint32_t index)
	{
		struct ivpu_param p {};

		p.param = what;
		p.index = index;
		if (ioctl(fd_, IVPU_IOCTL_GET_PARAM, &p) == -1)
			fail("get parameter " + std::to_string(what));
		return p.value;
	}

	void release(uint32_t handle) noexcept
	{
		struct ivpu_gem_close c {};

		c.handle = handle;
		(void)ioctl(fd_, IVPU_IOCTL_GEM_CLOSE, &c);
	}

	int fd_;
};

}  // namespace

std::unique_ptr<Device>
openDevice(const char *path)
{
	return std::make_unique<Ivpu>(path);
}

}  // namespace ivpurt_detail
