# Standalone CPU test. No CMake, engine, window, SDL, Vulkan or device.
$ErrorActionPreference = 'Stop'
$root = Resolve-Path "$PSScriptRoot/../.."
$out = Join-Path $root 'build/fence_model'
New-Item -ItemType Directory -Force -Path $out | Out-Null
$cpp = Get-Content "$root/src/engine/gpu/Renderer.cpp" -Raw
$header = Get-Content "$root/src/engine/gpu/Renderer.h" -Raw
function Export-Fragment($source, $start, $end, $name) {
    $i = $source.IndexOf($start)
    if ($i -lt 0 -or $i -ne $source.LastIndexOf($start)) { throw "Missing or ambiguous $start" }
    $j = $source.IndexOf($end, $i + 1)
    if ($j -lt 0) { throw "Missing $end" }
    Set-Content "$out/$name.inc" $source.Substring($i, $j - $i) -Encoding ascii
}
Export-Fragment $header 'static constexpr int kFramesInFlight' 'SDL_GPUGraphicsPipeline* skyPipeline_' ring
Export-Fragment $cpp 'auto& oldest = inFlight_' 'SDL_GPUTexture* swapchain' begin
Export-Fragment $cpp 'auto abandonFrame =' 'EnsureDepth(w, h);' abandon
Export-Fragment $cpp 'if (offscreen_ && capturePath_.empty())' 'if (!captureTexture)' submit
Export-Fragment $cpp 'SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);' 'capturePath_.clear();' capture
Export-Fragment $cpp 'SDL_WaitForGPUIdle(dev);' 'for (SDL_GPUGraphicsPipeline* p' shutdown
$exe = "$out/fence_model.exe"
& 'C:/Program Files/LLVM/bin/clang++.exe' -std=c++20 -Wall -Wextra -Werror -I $out "$PSScriptRoot/model.cpp" -o $exe
if ($LASTEXITCODE -ne 0) { throw 'CPU model compilation failed' }
& $exe
if ($LASTEXITCODE -ne 0) { throw 'CPU model failed' }
