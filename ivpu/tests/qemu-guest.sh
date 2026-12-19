#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# Copyright (c) 2026 EmberBSD contributors.
#
# run.sh of the EXTRA directory of the EmberBSD ivpu QEMU test.  The
# directory holds ivpurun, libivpurt.so, test_runtime and network.blob.
# The NPU is a model: the run proves the path from the network file to a
# finished job.  It computes no result.
cd "$(dirname "$0")" || exit 1
export LD_LIBRARY_PATH="$PWD"
set -e

IVPURT_TEST_BLOB=network.blob ./test_runtime

./ivpurun -n 3 -t 60000 -o /tmp/output network.blob > /tmp/ivpurun.log
cat /tmp/ivpurun.log
grep -q '^inference 2: ' /tmp/ivpurun.log
test -s /tmp/output0.bin

# A missing network and a missing device are errors.
if ./ivpurun /no/such/file; then exit 1; fi
if ./ivpurun -d /dev/no-such-device network.blob; then exit 1; fi

# A job that the stopped NPU refuses reports an error.
sysctl -w hw.ivpu0.stage=0
if ./ivpurun network.blob; then exit 1; fi
sysctl -w hw.ivpu0.stage=4
./ivpurun network.blob > /dev/null
