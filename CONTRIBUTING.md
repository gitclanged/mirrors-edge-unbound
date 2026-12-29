# Contributing

Read [the repository rules](AGENTS.md) and [build instructions](docs/BUILDING.md). Keep each change small, explain why it helps and work in the relevant module. Register new fixes with `UB_MODULE`.

- Keep one real tick per rendered frame at any rate. Use elapsed time. Match distance, height and timing at 62 Hz within 1%. Avoid frame caps, skipped updates and player interpolation.
- Check original bytes before patching. Log mismatches and leave those sites alone. Keep blocking work out of `DllMain`.
- Build and run the tests. List skipped tests and untested cases. For behaviour changes, compare the same fully loaded scene before and after and report settings, average FPS, 1% low and frame time. For timing, threading or presentation changes, also measure input delay.
- Keep private paths and personal data out of logs and patches. Never submit game files, extracted data, decompiled code or GPL project code. Back up any installed file before replacing it and document how to undo the change.
- Include the reason and evidence in the pull request. Changes need review and testing before merge.
