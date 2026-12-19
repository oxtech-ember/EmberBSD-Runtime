// SPDX-License-Identifier: BSD-2-Clause
// Copyright (c) 2026 EmberBSD contributors.
//
// Run a compiled network from the command line.

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <unistd.h>

#include "ivpurt.h"

static void
usage()
{
	std::fprintf(stderr, "usage: ivpurun [-d device] [-i input] "
	    "[-n count] [-o prefix] [-t timeout_ms] network\n");
	std::exit(2);
}

static unsigned
number(const char *s)
{
	char *end;

	errno = 0;
	const unsigned long v = std::strtoul(s, &end, 10);
	if (errno != 0 || end == s || *end != '\0' || v == 0 || v > 1000000000)
		usage();
	return v;
}

int
main(int argc, char **argv)
{
	const char *device = "/dev/ivpu0", *input = nullptr, *prefix = nullptr;
	unsigned count = 1, timeout = 10000;
	struct ivpurt *rt;
	char err[512] = "";
	size_t size;
	int ch, error;

	while ((ch = getopt(argc, argv, "d:i:n:o:t:")) != -1) {
		switch (ch) {
		case 'd':
			device = optarg;
			break;
		case 'i':
			input = optarg;
			break;
		case 'n':
			count = number(optarg);
			break;
		case 'o':
			prefix = optarg;
			break;
		case 't':
			timeout = number(optarg);
			break;
		default:
			usage();
		}
	}
	if (argc - optind != 1)
		usage();

	error = ivpurt_open(device, argv[optind], &rt, err, sizeof(err));
	if (error != 0) {
		std::fprintf(stderr, "ivpurun: %s: %s\n", std::strerror(error),
		    err);
		return 1;
	}
	for (unsigned i = 0; i < ivpurt_inputs(rt); i++) {
		ivpurt_input(rt, i, &size);
		std::printf("input %u: %zu bytes\n", i, size);
	}
	for (unsigned i = 0; i < ivpurt_outputs(rt); i++) {
		ivpurt_output(rt, i, &size);
		std::printf("output %u: %zu bytes\n", i, size);
	}

	/* The input file must hold the first input exactly. */
	if (input != nullptr) {
		void *to = ivpurt_input(rt, 0, &size);
		std::FILE *f = std::fopen(input, "rb");
		if (to == nullptr || f == nullptr ||
		    std::fread(to, 1, size, f) != size ||
		    std::fgetc(f) != EOF) {
			std::fprintf(stderr, "ivpurun: bad input file\n");
			return 1;
		}
		std::fclose(f);
	}

	for (unsigned n = 0; n < count; n++) {
		const auto start = std::chrono::steady_clock::now();
		error = ivpurt_infer(rt, timeout);
		if (error != 0) {
			std::fprintf(stderr, "ivpurun: inference %u: %s: %s\n",
			    n, std::strerror(error), ivpurt_error(rt));
			ivpurt_close(rt);
			return 1;
		}
		const std::chrono::duration<double, std::milli> ms =
		    std::chrono::steady_clock::now() - start;
		std::printf("inference %u: %.3f ms\n", n, ms.count());
	}

	for (unsigned i = 0; prefix != nullptr && i < ivpurt_outputs(rt);
	    i++) {
		const void *from = ivpurt_output(rt, i, &size);
		char path[1024];
		std::snprintf(path, sizeof(path), "%s%u.bin", prefix, i);
		std::FILE *f = std::fopen(path, "wb");
		if (f == nullptr || std::fwrite(from, 1, size, f) != size ||
		    std::fclose(f) != 0) {
			std::fprintf(stderr, "ivpurun: cannot write %s\n", path);
			return 1;
		}
	}
	ivpurt_close(rt);
	return 0;
}
