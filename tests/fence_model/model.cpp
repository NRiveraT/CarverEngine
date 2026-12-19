// CPU-only SDL lifetime model. Integers represent backing resources, never bytes of texture data.
#include <stdio.h>

#include <stdlib.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "line %d: %s failed\n", __LINE__, #expr); exit(1); } } while (0)

enum class Fault { None, Acquire, Allocate, Submit, Wait, Lost };
struct SDL_GPUFence { int serial; bool held; };
struct SDL_GPUCommandBuffer { bool recording; };

struct Queue {
  struct Submission {
    SDL_GPUFence fence{};
    int texture = -1; // -1 denotes a separate mesh upload
    bool retired = false;
  };
  Submission log[256]{};
  bool referenced[128]{};
  SDL_GPUCommandBuffer command{};
  int submitted = 0, completed = 0, retired = 0, allocated = 0;
  int frames = 0, peakFrames = 0, uploads = 0, waits = 0, cancelled = 0;
  Fault fault = Fault::None;

  SDL_GPUFence* submit(bool frame) {
    CHECK(submitted < 256);
    auto& entry = log[submitted++];
    entry.fence = {submitted, frame};
    if (frame) {
      int i = 0;
      while (i < allocated && referenced[i]) ++i;
      CHECK(i < 128);
      if (i == allocated) ++allocated;
      referenced[i] = true;
      entry.texture = i;
      if (++frames > peakFrames) peakFrames = frames;
    } else {
      ++uploads;
    }
    return &entry.fence;
  }

  // SDL can clean all completed submissions when waiting on any one fence.
  void clean() {
    while (retired < completed) {
      auto& entry = log[retired++];
      CHECK(!entry.retired);
      entry.retired = true;
      if (entry.texture < 0) --uploads;
      else {
        CHECK(referenced[entry.texture]);
        referenced[entry.texture] = false;
        --frames;
      }
    }
  }

  void verifyDrained() const {
    CHECK(!command.recording && frames == 0 && uploads == 0 && retired == submitted);
    for (int i = 0; i < submitted; ++i) CHECK(!log[i].fence.held);
    for (bool live : referenced) CHECK(!live);
  }
};

static SDL_GPUCommandBuffer* SDL_AcquireGPUCommandBuffer(Queue* q) {
  CHECK(!q->command.recording);
  if (q->fault == Fault::Acquire) return nullptr;
  q->command.recording = true;
  return &q->command;
}
static bool SDL_WaitForGPUFences(Queue* q, bool all, SDL_GPUFence** slot, int count) {
  CHECK(all && count == 1 && *slot && (*slot)->held);
  ++q->waits;
  if (q->fault == Fault::Wait || q->fault == Fault::Lost) return false;
  if (q->completed < (*slot)->serial) q->completed = (*slot)->serial;
  q->clean();
  return true;
}
static void SDL_ReleaseGPUFence(Queue*, SDL_GPUFence* fence) {
  CHECK(fence && fence->held);
  fence->held = false;
}
static bool SDL_WaitForGPUIdle(Queue* q) {
  if (q->fault == Fault::Lost) return false;
  q->completed = q->submitted;
  q->clean();
  return true;
}

struct Model {
#include "ring.inc"
  static_assert(kFramesInFlight == 2);
  int inFlightNext_ = 0;
  bool offscreen_ = true;
  struct Path { bool active = false; bool empty() const { return !active; } } capturePath_;
  Queue queue{};
  bool downloadHeld = false;
  int saved = 0;

  SDL_GPUFence* SDL_SubmitGPUCommandBufferAndAcquireFence(SDL_GPUCommandBuffer* cmd) {
    CHECK(cmd->recording);
    cmd->recording = false;
    if (queue.fault == Fault::Submit) return nullptr;
    return queue.submit(true);
  }
  void SDL_CancelGPUCommandBuffer(SDL_GPUCommandBuffer* cmd) {
    CHECK(cmd->recording);
    cmd->recording = false;
    ++queue.cancelled;
  }
  void SDL_SubmitGPUCommandBuffer(SDL_GPUCommandBuffer*) { CHECK(false); }
  void SDL_ReleaseGPUTransferBuffer(Queue*, int) { CHECK(downloadHeld); downloadHeld = false; }
  void SaveCapture(int, int, int) { CHECK(downloadHeld && queue.frames == 0); ++saved; }

  void frame(bool capture = false) {
    CHECK(!submissionFailed_);
    auto* dev = &queue;
    capturePath_.active = capture;
#include "begin.inc"
    bool swapchain = false;
#include "abandon.inc"
    if (queue.fault == Fault::Allocate) return abandonFrame();
#include "submit.inc"
    CHECK(capture);
    int download = 1, w = 1, h = 1;
    downloadHeld = true;
#include "capture.inc"
  }

  void shutdown() {
    auto* dev = &queue;
#include "shutdown.inc"
    CHECK(!downloadHeld);
    if (queue.fault != Fault::Lost) queue.verifyDrained();
  }
};

static void steady(bool fast) {
  Model m;
  auto& q = m.queue;
  for (int i = 0; i < 48; ++i) {
    if (i % 3 == 0) q.submit(false);
    m.frame();
    if (fast) q.completed = q.submitted;
    CHECK(!m.submissionFailed_ && q.frames <= 2 && q.allocated <= 2 && q.uploads <= 1);
    CHECK(q.retired + q.frames + q.uploads == q.submitted);
  }
  CHECK(q.waits == 46 && q.peakFrames == 2 && q.allocated == 2);
  printf("%s: %d backing IDs, %d waits, %d retired before shutdown\n",
              fast ? "pre-signaled" : "delayed", q.allocated, q.waits, q.retired);
  m.shutdown();
}

int main() {
  // Negative control: completed fences released without the SDL cleanup wait.
  Queue broken;
  for (int i = 0; i < 48; ++i) {
    auto* fence = broken.submit(true);
    broken.completed = broken.submitted;
    SDL_ReleaseGPUFence(&broken, fence);
  }
  CHECK(broken.frames == 48 && broken.allocated == 48 && broken.retired == 0);
  puts("poll-only control: 48 retained frames detected");
  SDL_WaitForGPUIdle(&broken);
  broken.verifyDrained();
  steady(false);
  steady(true);
  for (int n = 0; n <= 2; ++n) {
    Model m;
    for (int i = 0; i < n; ++i) m.frame();
    m.shutdown();
  }
  Model capture;
  capture.frame();
  capture.frame();
  capture.frame(true);
  CHECK(capture.saved == 1 && capture.queue.peakFrames <= 2);
  capture.frame();
  capture.shutdown();

  constexpr Fault failures[] = {Fault::Acquire, Fault::Allocate, Fault::Submit, Fault::Wait, Fault::Lost};
  for (Fault fault : failures) {
    Model m;
    m.frame();
    m.frame();
    m.queue.fault = fault;
    m.frame();
    CHECK(m.submissionFailed_ && m.queue.submitted == 2 && !m.queue.command.recording);
    CHECK(m.queue.cancelled == (fault == Fault::Allocate ? 1 : 0));
    m.shutdown();
    if (fault == Fault::Lost) {
      CHECK(m.queue.frames == 2); // cannot claim successful cleanup after a failed idle wait
      for (const auto& entry : m.queue.log) CHECK(!entry.fence.held);
    }
  }
  constexpr Fault captureFailures[] = {Fault::Submit, Fault::Wait};
  for (Fault fault : captureFailures) {
    Model m;
    m.queue.fault = fault;
    m.frame(true);
    CHECK(m.submissionFailed_ && !m.downloadHeld && m.saved == 0);
    m.shutdown();
  }
  puts("PASS: ring, uploads, capture, shutdown, acquire/allocation/submit/wait faults and device loss");
}


