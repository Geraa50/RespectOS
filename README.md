# RespectOS

[Русская версия](README_RU.md) · [Project handoff](CONTEXT.md) · [Design decisions](docs/DECISIONS.md)

**Design for a small operating system on M5Stack StickS3.** A new device opens a single chat terminal. Ask for a calculator, grant permissions and run the resulting application on the device. A paired computer generates and compiles the program. Once installed, a local application should survive a reboot and work without the computer.

**21 December 2026:** The custom kernel ran all eight commands and external Wasm3 programs on StickS3. USB installation uses separate volatile slots for graphics and calculator probes. See [build instructions](docs/KERNEL.md), [HYPE](docs/HYPE.md) and [test log](docs/TESTS.md).

## Design

`make demo-chat` exercises Russian USB requests, an isolated Zig build, confirmation and HYPE replacement. Local Qwen generates calculator expressions and selects a starting position for a hand-written Snake template. Both external applications run on StickS3 after the API stops. See [setup](docs/SERVER.md) and [walkthrough](docs/DEFENSE.md). RAM installs do not survive reset.

| Area | Target |
| --- | --- |
| Boot | Custom second-stage loader after the ESP32-S3 ROM. A modified vendor second stage is the schedule fallback. |
| Kernel | C and Xtensa assembly, preemptive scheduling on one CPU, per-task resource accounting. |
| User space | One foreground app, background services, local shell and English/Russian input. |
| Apps | C compiled to WebAssembly on the host. A `.hype` package carries executable code, a manifest and optional assets. |
| Connectivity | Wi-Fi preferred. A wired transport keeps installation testable while the Wi-Fi port is under development. |
| Host | Python, FastAPI, paired devices, replaceable AI provider, web UI and version history. |
| Future | A hardware abstraction layer keeps a future x86 port possible. No x86 build is claimed. |

## Start here

Read the [acceptance criteria](docs/SPECIFICATION.md), [hardware notes](docs/HARDWARE.md) and [implementation order](docs/ROADMAP.md). The first milestone is a boot trace and two tasks switching on a timer. The first end-to-end milestone is a calculator installed from a package without reflashing the OS.

The [Russian index](README_RU.md) links to the full design, test plan and demonstration script. Implementation comments should be minimal and in English. Original work uses the [MIT license](LICENSE). Third-party code and firmware retain their own licenses.
