// SPDX-License-Identifier: BSD-2-Clause
// Copyright (c) 2026 EmberBSD contributors.
//
// Run the runtime on a device in process memory.  Nothing is computed: the
// test checks what the runtime gives to the driver.  The environment variable
// IVPURT_TEST_BLOB names a network compiled for the NPU 3720.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

#include <unistd.h>

#include <vpu_jsm_job_cmd_api.h>

#include "ivpurt_device.hpp"

static unsigned checks, failures;

#define CHECK(x) do {							\
	checks++;							\
	if (!(x)) {							\
		failures++;						\
		std::printf("FAIL %d: %s\n", __LINE__, #x);		\
	}								\
} while (0)

namespace {

// State that lives longer than the device object.
struct State {
	std::map<uint32_t, ivpurt_detail::Buffer> live;
	std::map<uint32_t, ivpurt_detail::Memory> kind;
	uint32_t next_handle = 1;
	uint64_t next_address = 0x80000000;
	unsigned created = 0, fail_create_at = 0, submits = 0;
	int submit_error = 0;
	uint32_t job_status = 0;
	bool timeout = false;
	uint16_t id = 0xad1d;
	uint32_t tiles = 2, inference_version = 7 << 16;
	std::vector<uint32_t> handles;
	uint32_t offset = 0;
};

class Fake : public ivpurt_detail::Device {
public:
	explicit Fake(State &s) : s_(s) {}

	ivpurt_detail::DeviceInfo info() override
	{
		return {s_.id, 1, s_.tiles, s_.inference_version};
	}

	ivpurt_detail::Buffer create(size_t size, ivpurt_detail::Memory kind) override
	{
		if (++s_.created == s_.fail_create_at)
			throw ivpurt_detail::Error(ENOMEM, "injected");
		const size_t rounded = (size + 4095) & ~size_t(4095);
		ivpurt_detail::Buffer b{s_.next_handle++, s_.next_address, rounded,
		    static_cast<uint8_t *>(std::calloc(1, rounded))};
		if (b.map == nullptr)
			std::abort();
		s_.next_address += rounded + 4096;
		s_.live[b.handle] = b;
		s_.kind[b.handle] = kind;
		return b;
	}

	void destroy(const ivpurt_detail::Buffer &b) noexcept override
	{
		CHECK(s_.live.erase(b.handle) == 1);
		std::free(b.map);
	}

	uint64_t inferenceId() override { return 42; }

	void submit(const std::vector<uint32_t> &handles,
	    uint32_t offset) override
	{
		if (s_.submit_error != 0)
			throw ivpurt_detail::Error(s_.submit_error, "injected");
		s_.submits++;
		s_.handles = handles;
		s_.offset = offset;
	}

	uint32_t wait(uint32_t handle, unsigned) override
	{
		CHECK(!s_.handles.empty() && handle == s_.handles[0]);
		if (s_.timeout)
			throw ivpurt_detail::Error(ETIMEDOUT, "injected");
		return s_.job_status;
	}

private:
	State &s_;
};

int
load(State &s, const char *blob, struct ivpurt **rtp)
{
	char err[512] = "";
	const int error = ivpurt_detail::open(std::make_unique<Fake>(s), blob, rtp,
	    err, sizeof(err));

	if (error != 0)
		std::printf("  open: %d %s\n", error, err);
	return error;
}

// Count words of the other buffers that point into "t".
size_t
references(const State &s, const ivpurt_detail::Buffer &t)
{
	size_t hits = 0;

	for (auto &entry : s.live) {
		const ivpurt_detail::Buffer &b = entry.second;
		if (s.kind.at(entry.first) == ivpurt_detail::Memory::tensor)
			continue;
		for (size_t i = 0; i + 4 <= b.size; i += 4) {
			uint32_t word;
			std::memcpy(&word, b.map + i, 4);
			if (word >= static_cast<uint32_t>(t.address) &&
			    word < static_cast<uint32_t>(t.address + t.size))
				hits++;
		}
	}
	return hits;
}

void
withoutNetwork()
{
	State s;
	struct ivpurt *rt;

	CHECK(load(s, "/no/such/file", &rt) == ENOENT);
	CHECK(rt == nullptr);
	CHECK(load(s, "/dev/null", &rt) == ENOEXEC);

	char path[] = "/tmp/ivpurt-test.XXXXXX";
	const int fd = mkstemp(path);
	CHECK(fd != -1);
	std::FILE *f = fdopen(fd, "wb");
	for (int i = 0; i < 8192; i++)
		std::fputc(i * 7, f);
	std::fclose(f);
	CHECK(load(s, path, &rt) == ENOEXEC);
	s.id = 0x643e;	/* a later NPU */
	CHECK(load(s, path, &rt) == ENOTSUP);
	unlink(path);
	CHECK(s.live.empty());
}

void
withNetwork(const char *blob)
{
	State s;
	struct ivpurt *rt;
	size_t size;

	CHECK(load(s, blob, &rt) == 0);
	if (rt == nullptr)
		return;
	const unsigned allocations = s.created;
	CHECK(ivpurt_inputs(rt) >= 1 && ivpurt_outputs(rt) >= 1);
	CHECK(ivpurt_input(rt, ivpurt_inputs(rt), &size) == nullptr);
	CHECK(ivpurt_output(rt, ivpurt_outputs(rt), &size) == nullptr);
	std::printf("  %u buffers\n", static_cast<unsigned>(s.live.size()));

	CHECK(ivpurt_infer(rt, 1000) == 0);
	CHECK(s.submits == 1);
	CHECK(s.handles.size() == s.live.size());
	std::map<uint32_t, int> seen;
	for (uint32_t h : s.handles)
		CHECK(s.live.count(h) == 1 && seen[h]++ == 0);

	const ivpurt_detail::Buffer cb = s.live.at(s.handles.at(0));
	CHECK(s.kind.at(cb.handle) == ivpurt_detail::Memory::command);
	CHECK(s.offset % 64 == 0 && s.offset + 256 <= cb.size);
	vpu_cmd_buffer_header_t header;
	std::memcpy(&header, cb.map + s.offset, sizeof(header));
	CHECK(header.context_save_area_address == cb.address);
	CHECK(header.api_version == (4u << 16 | 17));
	CHECK(header.cmd_offset % 8 == 0);
	vpu_cmd_inference_execute_t cmd;
	std::memcpy(&cmd, cb.map + s.offset + header.cmd_offset, sizeof(cmd));
	CHECK(header.cmd_buffer_size ==
	    header.cmd_offset + sizeof(cmd) + sizeof(vpu_cmd_fence_t));
	CHECK(cmd.header.type == VPU_CMD_INFERENCE_EXECUTE);
	CHECK(cmd.header.size == sizeof(cmd));
	CHECK(cmd.inference_id == 42);
	bool found = false;
	for (auto &entry : s.live) {
		if (entry.second.address == cmd.host_mapped_inference.address) {
			found = true;
			CHECK(cmd.host_mapped_inference.width ==
			    entry.second.size);
		}
	}
	CHECK(found);

	/* The loader wrote the address of every tensor somewhere. */
	for (auto &entry : s.live) {
		if (s.kind.at(entry.first) != ivpurt_detail::Memory::tensor)
			continue;
		const size_t n = references(s, entry.second);
		std::printf("  tensor of %zu bytes: %zu references\n",
		    entry.second.size, n);
		CHECK(n > 0);
	}
	for (unsigned i = 0; i < ivpurt_inputs(rt); i++) {
		void *p = ivpurt_input(rt, i, &size);
		CHECK(p != nullptr && size != 0);
		std::memset(p, 0x5a, size);
	}
	for (unsigned i = 0; i < ivpurt_outputs(rt); i++) {
		CHECK(ivpurt_output(rt, i, &size) != nullptr && size != 0);
		std::printf("  output %u: %zu bytes\n", i, size);
	}

	/* A refused submission leaves the network usable. */
	s.submit_error = ENODEV;
	CHECK(ivpurt_infer(rt, 1000) == ENODEV);
	s.submit_error = 0;
	CHECK(ivpurt_infer(rt, 1000) == 0);

	/* A failed job does not. */
	s.job_status = 256;
	CHECK(ivpurt_infer(rt, 1000) == EIO);
	CHECK(std::strstr(ivpurt_error(rt), "256") != nullptr);
	s.job_status = 0;
	CHECK(ivpurt_infer(rt, 1000) == EIO);
	ivpurt_close(rt);
	CHECK(s.live.empty());

	CHECK(load(s, blob, &rt) == 0);
	s.timeout = true;
	CHECK(ivpurt_infer(rt, 1) == ETIMEDOUT);
	s.timeout = false;
	CHECK(ivpurt_infer(rt, 1000) == EIO);
	ivpurt_close(rt);
	CHECK(s.live.empty());

	/* Each allocation can fail.  Nothing may stay. */
	for (unsigned k = 1; k <= allocations; k++) {
		State t;
		t.fail_create_at = k;
		char err[512];
		CHECK(ivpurt_detail::open(std::make_unique<Fake>(t), blob, &rt, err,
		    sizeof(err)) != 0);
		CHECK(rt == nullptr && t.live.empty());
	}

	/* The network needs both tiles and this interface version. */
	State one;
	one.tiles = 1;
	CHECK(load(one, blob, &rt) == ENOEXEC);
	CHECK(one.live.empty());
}

}  // namespace

// The test replaces the real device.
std::unique_ptr<ivpurt_detail::Device>
ivpurt_detail::openDevice(const char *)
{
	throw ivpurt_detail::Error(ENXIO, "no device in the test");
}

int
main()
{
	const char *blob = std::getenv("IVPURT_TEST_BLOB");

	withoutNetwork();
	if (blob != nullptr)
		withNetwork(blob);
	else
		std::printf("IVPURT_TEST_BLOB is not set: partial run\n");
	std::printf("%s: %u checks, %u failures\n",
	    failures ? "FAIL" : "PASS", checks, failures);
	return failures != 0;
}
