# Tools beyond the template

The Dockerfile uses the template's base image (`debian:bookworm-slim`, same digest). It leaves out the template's Icarus Verilog, which this task doesn't use, and installs the packages below. Everything is a pinned Debian package, and the runner works offline once the image is built.

| Tool | Version | Used for | Why the template's tools don't cover it |
| --- | --- | --- | --- |
| Verilator | 5.006-3 | The simulators in `tests/*/bin` are Verilator builds. | The harness `tests/visible/tb.cpp` is C++. It models the window RAM, drives random timing on every port, and checks every output byte and handshake at every edge. A suite runs once on the correct design and up to once per broken version, 89 simulators in all, so it needs a fast compiled simulator. |
| g++, make | 12.2.0 (`g++=4:12.2.0-3`), 4.3-4.1 | Verilator builds, and the C++ runtime the simulators link against | Verilator generates C++ that has to be compiled. |
| python3 | 3.11.2-1+b1 | Not used by the runner | For the solver's own scripts, for example generating streams with Python's zlib module. |

The simulators ship prebuilt and stripped, so the solver doesn't see any design source.
