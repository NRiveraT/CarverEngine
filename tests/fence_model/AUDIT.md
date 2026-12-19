# Offscreen resource lifetime audit

Scope is the Windows CarverEngine source and SDL release-3.4.16 Vulkan backend.
This is a source audit and a CPU model, not a measurement of GPU memory.

## Stage 1

- Gpu.cpp claims the window even when App.cpp hides it. Renderer.cpp 448-477
  skips swapchain acquisition offscreen. SDL_gpu_vulkan.c 10829-10831 and
  10949 gate submission cleanup on a swapchain request or zero claimed windows.
- SDL lines 9783-9799 and 9822 onward show that polling and releasing a fence
  do not retire submitted command buffers. Completed work can still retain
  texture references. Cycling seeks an unreferenced backing (5983, 6028).
  Both sun and scene depth request cycling (Renderer.cpp 417, 626).
- Renderer.cpp 448-457 waits even on an already signaled slot before recording.
  SDL lines 10709-10754 scan completed submissions, clean them and process
  pending destroys. Successful offscreen submissions (732-737) occupy one
  of two slots. On the third frame or later the oldest slot must have been
  retired before another frame uses that slot. This bounds frame submissions,
  not mesh upload counts, the driver's memory or all transient allocations.
- A capture waits on its own fence and releases the download and fence
  (758-780). An existing ring slot can still hold a completed fence until reuse.
  Offscreen allocation failures cancel before submission. Wait, acquire and
  submission errors flag failure and App.cpp 513-523 ends the loop.
- Gpu.cpp 94-174 batches mesh uploads. A successful submit releases its
  transfer handle. SDL defers destruction while referenced. A later frame
  wait or idle cleans completed uploads. Partial allocation cancels the copy
  and drops the partially built mesh buffers. Mesh owners call DestroyMesh.
- Renderer.cpp 81-235 creates pipelines, samplers, shadow texture and light
  and overlay buffers. Shader handles are released after pipeline creation.
  Resizes release the old target, depth, overlay or upload buffer. Sky
  replacement releases the old texture and transient staging handle. Renderer
  shutdown (244-259) waits idle and releases ring fences and persistent handles.
  App and Gpu also wait idle before device destruction.
- Visible frames use swapchain cleanup. At line 470 a failed acquire and a
  minimized window share an unchecked empty submit. Some begin-pass results
  are unchecked. Device loss and failed idle waits are not recovered. SDL
  waits can block indefinitely. A watchdog is not proof of recovery.
  These are open issues outside the successful offscreen ring proof.

## Stage 2

The standalone runner extracts selected production C++ statements and compiles
them against a fixed-size CPU queue. No SDL, renderer library, shaders or window
are loaded. Backing IDs model one cycled depth resource. Submitted, completed
and retired are separate states. The poll-only control models the failing
sequence, not every scheduling choice of the old timing implementation.
A failed wait returns immediately in the model. This cannot test a real hang.
The model excludes real allocation sizes, driver behavior, draw recording,
present, SDL internals and ImGui. A capture uses a fake download handle.
Passing is necessary evidence for this mechanism only. It cannot establish
the cause of the Windows freeze or certify the hardware path.

## Observed results, 2026-12-17

Claude Code reviewed the audit and runner before compilation, then reviewed
the final CPU-only model and extracted fragments after a header compatibility
change. The final standalone executable exited 0.

| Case | Frame submissions | Peak backing IDs | Fence waits | Retired before idle |
| --- | ---: | ---: | ---: | ---: |
| Poll-only control | 48 | 48 | 0 | 0 of 48 |
| Delayed completion | 48 | 2 | 46 | 62 of 64 |
| Already signaled | 48 | 2 | 46 | 63 of 64 |

The two corrected cases each include 16 separate upload submissions. Both
drained all 64 on normal shutdown. Empty and partial shutdown, capture,
acquire, allocation, submit and wait failure checks passed. The simulated
lost device returned failure on wait and idle. Both fence handles were
released but two submissions remained unretired, as expected. This test
checks error handling, not device recovery. No engine or GPU test was run.
