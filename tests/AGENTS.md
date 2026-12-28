# Carver tests

Use the project's doctest style and the [verification guide](../tools/workflow/README.md). Test the failing behavior through its real entry point and include a known-good control.

- Use a uniquely owned fixture. Verify its resolved project and output paths before any writes. Seed a same-name file, exercise early exit and compare protected inputs by hash. Clean up only the fixture you created.
- Until move tests are isolated, keep direct test binaries and CTest away from authored projects. The six-case runner stages private inputs and verifies the source inventory. Preserve the original assertions and baseline.
- For C++ changes, rebuild the affected target before interpreting results. `.\Carver.cmd build checks` and `.\Carver.cmd run-tests` use the workflow build. The latter covers six specific regressions only. A new doctest needs proof that its own case executed safely.
- Separate failure, setup error and missing measurement. Record the test name, control, expected value, observed value, build identity and evidence path.
