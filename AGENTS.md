# Terminal Tower — Agent Guidelines

## Project

This repository contains a terminal-based, two-player game written in C. The client and server communicate over UDP using the custom message format declared in `src/include/protocol.h`. Keep changes aligned with the current implementation; the sprint documents describe design intent and may not reflect every implemented behavior.

## Repository Structure

- `src/client.c`: client networking, terminal input, and rendering.
- `src/server.c`: UDP server, player sessions, and session threads.
- `src/game.c` and `src/include/game.h`: shared game and player state.
- `src/protocol.c` and `src/include/protocol.h`: message types, serialization, and UDP helpers.
- `src/queue.c` and `src/include/queue.h`: mutex-protected fixed-capacity queue.
- `docs/`: sprint specifications, design notes, and execution reports.

Keep shared game, protocol, and queue behavior in their corresponding modules rather than duplicating it in the client or server.

## Read Documentation on Demand

Before changing behavior, read the relevant code and the matching document(s) below. Do not load unrelated sprint documents for routine changes.

- UDP message format, message types, serialization, or connection lifecycle: [Protocol Specification](docs/sprint_1/sprint_1_protocol.md).
- Game states, transitions, or game rules: [Game FSM Design](docs/sprint_1/sprint_1_fsm.md) and [Game Statement of Work](docs/sprint_0/sprint_0_sow.md).
- Server threads, shared state, or synchronization: [Concurrency and Game Behavior Design](docs/sprint_2/sprint_2_concurrency.md).
- Existing gameplay connection flow or recorded client/server behavior: [Intermediate Gameplay Execution Log](docs/sprint_3/sprint_3_intermediate_gameplay_execution_log.md).
- Cisco Modeling Labs topology, addressing, DNS, or network verification: [Sprint 4 Topology](docs/sprint_4/sprint_4_topology.yaml) and [Sprint 4 Network Report](docs/sprint_4/sprint_4_network_report.md).

These documents are design notes and historical artifacts, not necessarily descriptions of current behavior. When they differ from the implementation, verify the code and tests, follow the task's intended behavior, and update relevant documentation when behavior changes.

## C and Design Conventions

- Follow the existing C style: four-space indentation, braces on the same line, `snake_case` names, and declarations in the corresponding `src/include/*.h` file when shared across translation units.
- Use the existing `Message`, `Game`, `Player`, `Queue`, and `Result` types and protocol constants. Keep client and server behavior consistent with shared serialization and message definitions.
- Treat network input as untrusted. Validate lengths, types, and bounds before reading or copying data; do not assume received UDP datagrams are complete or well-formed.
- Preserve the wire format and message semantics unless the task explicitly changes the protocol. When changing it, update both endpoints and the relevant protocol documentation together.
- Protect shared mutable state with the established mutex/queue patterns. Keep lock ownership and release paths clear, and avoid holding locks while doing blocking network or terminal I/O.
- Check return values from system calls, allocation, and pthread operations. Report failures through the existing error-reporting style rather than silently continuing.
- Keep changes focused. Do not reformat or alter unrelated files, especially sprint artifacts.

## Build and Verification

- Build both programs with `make`; the Makefile produces `client` and `server`.
- Remove generated executables with `make clean`.
- There is no automated test target in the Makefile. For C changes, at minimum run `make` and report any additional checks performed. Add or update tests if a test framework is introduced.
- Update relevant design documentation when changing externally observable behavior or the protocol; do not treat design documents as proof that a behavior already exists in code.