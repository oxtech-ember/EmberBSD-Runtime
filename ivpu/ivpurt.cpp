// SPDX-License-Identifier: BSD-2-Clause
// Copyright (c) 2026 EmberBSD contributors.
//
// Load a compiled network with the Intel ELF loader and run it.

#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>

#include <vpux_elf/accessor.hpp>
#include <vpux_elf/types/vpu_extensions.hpp>
#include <vpux_headers/buffer_manager.hpp>
#include <vpux_headers/device_buffer_container.hpp>
#include <vpux_hpi.hpp>

#include <vpu_jsm_job_cmd_api.h>

#include "ivpurt_device.hpp"

namespace ivpurt_detail {
namespace {

constexpr size_t page = 4096;
constexpr size_t blob_max = size_t(1) << 30;

// Gives the loader its memory.  The loader knows buffers by NPU address.
class Manager : public elf::BufferManager {
public:
	explicit Manager(Device &d) : dev_(d) {}
	~Manager()
	{
		for (auto &entry : buffers_)
			dev_.destroy(entry.second);
	}

	elf::DeviceBuffer allocate(const elf::BufferSpecs &spec) override
	{
		Memory kind = Memory::data;

		if (spec.procFlags & elf::SHF_EXECINSTR)
			kind = Memory::code;
		else if (spec.procFlags & elf::VPU_SHF_PROC_SHAVE)
			kind = Memory::shave;
		return get(spec.size, spec.alignment, kind);
	}

	elf::DeviceBuffer get(size_t size, size_t align, Memory kind)
	{
		if (align > page && (align & (align - 1)) != 0)
			throw Error(ENOEXEC, "bad section alignment");
		// An empty section still needs an address of its own.
		size_t want = size != 0 ? size : 1;
		if (align > page)
			want += align;
		if (want < size || want > blob_max)
			throw Error(ENOMEM, "section is too large");
		Buffer b = dev_.create(want, kind);
		uint64_t address = b.address;
		if (align > page)
			address = (address + align - 1) & ~uint64_t(align - 1);
		try {
			buffers_.emplace(address, b);
		} catch (...) {
			dev_.destroy(b);
			throw;
		}
		return elf::DeviceBuffer(
		    size != 0 ? b.map + (address - b.address) : nullptr,
		    address, size);
	}

	void deallocate(elf::DeviceBuffer &d) override
	{
		auto it = buffers_.find(d.vpu_addr());

		if (it == buffers_.end())
			return;
		dev_.destroy(it->second);
		buffers_.erase(it);
	}

	void lock(elf::DeviceBuffer &) override {}
	void unlock(elf::DeviceBuffer &) override {}

	size_t copy(elf::DeviceBuffer &to, const uint8_t *from,
	    size_t count) override
	{
		if (count > to.size())
			throw Error(ENOEXEC, "section does not fit its buffer");
		std::memcpy(to.cpu_addr(), from, count);
		return count;
	}

	const Buffer &find(uint64_t address) const
	{
		auto it = buffers_.find(address);

		if (it == buffers_.end())
			throw Error(ENOEXEC, "loader used an unknown address");
		return it->second;
	}

	std::vector<uint32_t> handles() const
	{
		std::vector<uint32_t> h;

		for (auto &entry : buffers_)
			h.push_back(entry.second.handle);
		return h;
	}

private:
	Device &dev_;
	std::map<uint64_t, Buffer> buffers_;
};

// Layout of the command buffer, as the Intel user-space driver builds it.
struct Commands {
	uint8_t context[VPU_CONTEXT_SAVE_AREA_SIZE];
	uint64_t fence[8];
	vpu_cmd_buffer_header_t header;
	vpu_cmd_fence_t sync[2];
	vpu_cmd_inference_execute_t inference;
	vpu_cmd_fence_t nop;
};
static_assert(offsetof(Commands, header) % 64 == 0, "header alignment");

std::vector<uint8_t>
readBlob(const char *path)
{
	std::ifstream in(path, std::ios::binary | std::ios::ate);

	if (!in)
		throw Error(ENOENT, std::string("cannot open ") + path);
	const std::streamoff size = in.tellg();
	if (size <= 0 || static_cast<size_t>(size) > blob_max)
		throw Error(ENOEXEC, "bad size of the network file");
	std::vector<uint8_t> data(static_cast<size_t>(size));
	in.seekg(0);
	if (!in.read(reinterpret_cast<char *>(data.data()), size))
		throw Error(EIO, "cannot read the network file");
	return data;
}

}  // namespace
}  // namespace ivpurt_detail

using ivpurt_detail::Buffer;
using ivpurt_detail::Error;
using ivpurt_detail::Memory;

struct ivpurt {
	using Access = elf::DDRAccessManager<elf::DDRNeverEmplace,
	    elf::AllocatedDeviceBufferFactory>;

	// Destruction runs bottom up: the loader frees through the manager.
	std::unique_ptr<ivpurt_detail::Device> device;
	std::vector<uint8_t> blob;
	std::unique_ptr<ivpurt_detail::Manager> manager;
	std::shared_ptr<elf::AllocatedDeviceBufferFactory> factory;
	std::unique_ptr<Access> access;
	std::unique_ptr<elf::HostParsedInference> hpi;
	std::vector<elf::DeviceBuffer> in, out, profiling;
	std::vector<uint32_t> handles;
	Buffer commands{};
	bool dead = false;
	std::string error;

	void load(const char *path);
};

void
ivpurt::load(const char *path)
{
	blob = ivpurt_detail::readBlob(path);

	const ivpurt_detail::DeviceInfo info = device->info();
	// Meteor Lake, Arrow Lake: the NPU 3720.
	if (info.id != 0x7d1d && info.id != 0xad1d)
		throw Error(ENOTSUP, "this NPU is not supported");

	manager = std::make_unique<ivpurt_detail::Manager>(*device);
	factory = std::make_shared<elf::AllocatedDeviceBufferFactory>(
	    manager.get());
	access = std::make_unique<Access>(blob.data(), blob.size(), factory);

	const elf::DeviceDescriptor descriptor{sizeof(descriptor), info.id,
	    info.revision, info.tiles};
	const elf::HPIConfigs config{
	    {info.inference_version >> 16, info.inference_version & 0xffff, 0},
	    elf::platform::ArchKind::NPU3720};
	hpi = std::make_unique<elf::HostParsedInference>(manager.get(),
	    access.get(), config, &descriptor);
	hpi->load();

	in = hpi->getInputBuffers();
	out = hpi->getOutputBuffers();
	profiling = hpi->getProfBuffers();
	for (auto *ports : {&in, &out, &profiling}) {
		for (auto &port : *ports)
			port = manager->get(port.size(), 0, Memory::tensor);
	}
	for (auto *ports : {&in, &out}) {
		for (auto &port : *ports)
			std::memset(port.cpu_addr(), 0, port.size());
	}
	hpi->applyInputOutput(in, out, profiling);

	const elf::DeviceBuffer parsed = hpi->getParsedInference();
	const Buffer &descriptor_buffer = manager->find(parsed.vpu_addr());
	if (descriptor_buffer.size > UINT32_MAX)
		throw Error(ENOEXEC, "inference descriptor is too large");

	elf::DeviceBuffer cb = manager->get(sizeof(ivpurt_detail::Commands), 0,
	    Memory::command);
	commands = manager->find(cb.vpu_addr());

	ivpurt_detail::Commands c{};
	c.header.context_save_area_address = commands.address;
	c.header.cmd_offset = offsetof(ivpurt_detail::Commands, inference) -
	    offsetof(ivpurt_detail::Commands, header);
	c.header.cmd_buffer_size = c.header.cmd_offset + sizeof(c.inference) +
	    sizeof(c.nop);
	c.header.api_version = VPU_JSM_JOB_CMD_API_VER_MAJOR << 16 |
	    VPU_JSM_JOB_CMD_API_VER_MINOR;
	c.inference.header.type = VPU_CMD_INFERENCE_EXECUTE;
	c.inference.header.size = sizeof(c.inference);
	c.inference.inference_id = device->inferenceId();
	c.inference.host_mapped_inference.address = parsed.vpu_addr();
	c.inference.host_mapped_inference.width =
	    static_cast<uint32_t>(descriptor_buffer.size);
	c.nop.header.type = VPU_CMD_NOP;
	c.nop.header.size = sizeof(c.nop);
	std::memcpy(commands.map, &c, sizeof(c));

	// The job lists every buffer, the command buffer first.
	handles.push_back(commands.handle);
	for (uint32_t h : manager->handles()) {
		if (h != commands.handle)
			handles.push_back(h);
	}
}

namespace ivpurt_detail {

int
open(std::unique_ptr<Device> device, const char *blob, struct ::ivpurt **rtp,
    char *err, size_t errlen)
{
	int code;
	std::string what;

	*rtp = nullptr;
	try {
		auto rt = std::make_unique<struct ::ivpurt>();
		rt->device = std::move(device);
		rt->load(blob);
		*rtp = rt.release();
		return 0;
	} catch (const Error &e) {
		code = e.code;
		what = e.what();
	} catch (const std::bad_alloc &) {
		code = ENOMEM;
		what = "out of memory";
	} catch (const std::exception &e) {
		// The loader rejects the file.
		code = ENOEXEC;
		what = e.what();
	}
	if (errlen != 0)
		std::snprintf(err, errlen, "%s", what.c_str());
	return code;
}

}  // namespace ivpurt_detail

extern "C" {

int
ivpurt_open(const char *device, const char *blob, struct ivpurt **rtp,
    char *err, size_t errlen)
{
	std::unique_ptr<ivpurt_detail::Device> d;

	*rtp = nullptr;
	try {
		d = ivpurt_detail::openDevice(device);
	} catch (const Error &e) {
		if (errlen != 0)
			std::snprintf(err, errlen, "%s", e.what());
		return e.code;
	} catch (const std::bad_alloc &) {
		return ENOMEM;
	}
	return ivpurt_detail::open(std::move(d), blob, rtp, err, errlen);
}

void
ivpurt_close(struct ivpurt *rt)
{
	delete rt;
}

unsigned
ivpurt_inputs(const struct ivpurt *rt)
{
	return rt->in.size();
}

unsigned
ivpurt_outputs(const struct ivpurt *rt)
{
	return rt->out.size();
}

void *
ivpurt_input(struct ivpurt *rt, unsigned i, size_t *size)
{
	if (i >= rt->in.size())
		return nullptr;
	if (size != nullptr)
		*size = rt->in[i].size();
	return rt->in[i].cpu_addr();
}

const void *
ivpurt_output(struct ivpurt *rt, unsigned i, size_t *size)
{
	if (i >= rt->out.size())
		return nullptr;
	if (size != nullptr)
		*size = rt->out[i].size();
	return rt->out[i].cpu_addr();
}

int
ivpurt_infer(struct ivpurt *rt, unsigned timeout_ms)
{
	try {
		if (rt->dead)
			throw Error(EIO, "a job failed: open the network again");
		rt->device->submit(rt->handles,
		    offsetof(ivpurt_detail::Commands, header));
		// From here the NPU owns the buffers until the job ends.
		rt->dead = true;
		const uint32_t status =
		    rt->device->wait(rt->commands.handle, timeout_ms);
		if (status != 0)
			throw Error(EIO, "job status " + std::to_string(status));
		rt->dead = false;
		return 0;
	} catch (const Error &e) {
		rt->error = e.what();
		return e.code;
	} catch (const std::exception &e) {
		rt->error = e.what();
		return EIO;
	}
}

const char *
ivpurt_error(const struct ivpurt *rt)
{
	return rt->error.c_str();
}

}  // extern "C"
