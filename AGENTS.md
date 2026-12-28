# goTapFirmware agent profile

Read `../goTOV-platform/goTOV-Interfaces/AGENTS.md` and the relevant role playbook first.
This repository contains the ESP32-S3/Arduino/PlatformIO tap-display firmware;
`config.h` remains ignored and credentials must never enter source or logs.

## Boundary and focused context

Any backend API, OTA payload, firmware protocol, or shared configuration used
outside this repository requires a versioned contract in
`../goTOV-platform/goTOV-Interfaces/<domain>/<version>/`. Start shared work with the active
priority/status under `../goTOV-platform/goTOV-Interfaces/agents/work/`, then load only the
named contract and affected firmware path. `Skills/` is optional reference
material: read one relevant file only, never the directory wholesale.

## Implementation and delivery

- Keep loop/UI/network work non-blocking; avoid unnecessary dynamic allocation
  in hot paths and keep ISRs minimal.
- Run `pio run` for firmware changes and add focused tests where the project
  supports them.
- Use a fresh `feature/`, `fix/`, `refactor/`, or `chore/` branch, Conventional
  Commits, and a PR to `main`; never commit directly to `main`.
- Use the shared compact hand-off and do not claim a hardware/API integration
  is verified without the applicable contract and device evidence.
