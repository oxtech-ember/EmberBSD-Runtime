# ivpurt: run a compiled network on the Intel NPU

`libivpurt` runs one network that was compiled for the Intel NPU 3720
(Meteor Lake, Arrow Lake). It is the user-space half of the EmberBSD
[`ivpu` driver](https://github.com/oxtech-ember/EmberBSD/tree/main/sys/dev/pci/ivpu).
It does not compile networks.

**State.** Experimental. On 2026-12-20 it ran two YOLO26n-seg networks
(640x640 input) on a real NPU 3720 in an MSI Vector 17 HX: 40 jobs, outputs
equal to the CPU reference, about 10 ms per inference after the first call.
The tests in QEMU use a model of the NPU, which computes nothing.

## Layers

| Part | Owner |
|---|---|
| Firmware, memory protection, job queues, recovery | the `ivpu` driver |
| Sections and relocations of the compiled file | Intel `npu_compiler_elf` (Apache-2.0) |
| Buffers, the command buffer, one inference | this library |
| Images, decoding of the outputs, policy | the application |

## Interface

See [`ivpurt.h`](ivpurt.h).

* `ivpurt_open` loads a file and allocates every buffer. It gives back 0 or
  an errno value and a message.
* `ivpurt_input` and `ivpurt_output` give the tensor buffers of the handle.
  They stay valid until `ivpurt_close`. Order, size and element type are
  those of the compiled network.
* `ivpurt_infer` runs the network once and waits. The library does not
  convert data.
* One handle belongs to one thread at a time.

| Error | Meaning |
|---|---|
| `ENOENT`, `ENXIO` | no device, no driver, or no file |
| `ENODEV` | the driver did not start the firmware (`hw.ivpu0.stage`) |
| `ENOTSUP` | the NPU is not a 3720 |
| `ENOEXEC` | the loader rejects the file: not a network, other NPU, other interface version or tile count |
| `ENOMEM` | no memory or address space |
| `ETIMEDOUT` | the job did not finish in the given time |
| `EIO` | the job failed |

After `ETIMEDOUT` or `EIO` from a submitted job the handle is dead. Close it
and open the network again. A refused submission (`ENODEV`) leaves the handle
usable.

## Build

The library needs the source of
[`npu_compiler_elf`](https://github.com/openvinotoolkit/npu_compiler_elf) at
commit `5f0cf383811c2481fac8799b31bbe88d83e1562d` and the `sys` directory of
the EmberBSD sources.

```sh
cmake -S ivpu -B build -DCMAKE_BUILD_TYPE=Release \
    -DNPU_ELF_SOURCE_DIR=/path/to/npu_compiler_elf \
    -DEMBERBSD_SYS_DIR=/path/to/EmberBSD/sys
cmake --build build --target ivpurt ivpurun
```

There is no package in EmberBSD-Ports yet.

## Command

```sh
ivpurun [-d device] [-i input] [-n count] [-o prefix] [-t timeout_ms] network
```

`ivpurun` prints the tensor sizes and the time of each inference. `-i` fills
the first input from a file of exactly that size. `-o` writes each output to
`<prefix><number>.bin`.

## Tests

The host test needs no NPU and no EmberBSD. It replaces the driver with
process memory and checks what the library gives to it.

```sh
cmake -S ivpu -B build -DNPU_ELF_SOURCE_DIR=/path/to/npu_compiler_elf
cmake --build build --target test_runtime
IVPURT_TEST_BLOB=/path/to/network.blob build/test_runtime
```

Without `IVPURT_TEST_BLOB` only the error paths run. The repository holds no
compiled network.

[`tests/qemu-guest.sh`](tests/qemu-guest.sh) runs the library with the real
driver in a QEMU guest. Use it as `run.sh` in the `EXTRA` directory of the
driver test `tests/dev/pci/ivpu/qemu/run.sh` of EmberBSD.

## Third-party code

`third_party/intel/include/vpu_jsm_job_cmd_api.h` is the unmodified job
command interface of the NPU firmware, MIT license, from
[`intel/linux-npu-driver`](https://github.com/intel/linux-npu-driver) commit
`ad10c532ab076ecd89473366a8e488a2944d524b` (`firmware/include/api`).

The command buffer layout follows the user-space driver of the same commit.
