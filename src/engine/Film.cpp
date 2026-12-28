#include "Film.h"

#include <SDL3/SDL_log.h>
#include <SDL3/SDL_render.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>

namespace cave {

bool Film::Wants(int frame) const
{
  if (!On()) return false;
  if (!at.empty()) return std::find(at.begin(), at.end(), frame) != at.end();
  return frame >= from && (frame - from) % std::max(every, 1) == 0;
}

void Film::Moment(int frame, double seconds)
{
  char text[64];
  std::snprintf(text, sizeof(text), "%d  %.2f s", frame, seconds);
  label_ = text;
  frame_ = frame;
}

void Film::Add(SDL_Surface* picture)
{
  SDL_Rect part{crop.x, crop.y, crop.z, crop.w};
  const SDL_Rect whole{0, 0, picture->w, picture->h};
  if (part.w <= 0 || part.h <= 0 || !SDL_GetRectIntersection(&part, &whole, &part)) part = whole;
  if (!raw.empty()) {
    std::error_code ignored;
    std::filesystem::create_directories(raw, ignored);
    char name[32];
    std::snprintf(name, sizeof(name), "/%04d.png", frame_);
    SDL_SavePNG(picture, (raw + name).c_str());
  }
  const int width = std::max(tile, 32), height = std::max(1, width * part.h / part.w);
  std::shared_ptr<SDL_Surface> small(SDL_CreateSurface(width, height, SDL_PIXELFORMAT_XRGB8888), SDL_DestroySurface);
  // Halve first: one linear step over more than half the size skips pixels.
  std::shared_ptr<SDL_Surface> from(SDL_CreateSurface(part.w, part.h, SDL_PIXELFORMAT_XRGB8888), SDL_DestroySurface);
  if (!small || !from || !SDL_BlitSurface(picture, &part, from.get(), nullptr)) return;
  while (from->w > 2 * width) {
    std::shared_ptr<SDL_Surface> half(SDL_ScaleSurface(from.get(), from->w / 2, std::max(1, from->h / 2), SDL_SCALEMODE_LINEAR), SDL_DestroySurface);
    if (!half) break;
    from = half;
  }
  SDL_BlitSurfaceScaled(from.get(), nullptr, small.get(), nullptr, SDL_SCALEMODE_LINEAR);
  shots_.push_back({small, label_});
}

bool Film::Save() const
{
  if (shots_.empty()) {
    SDL_Log("The film has no pictures.");
    return false;
  }
  const int wide = std::clamp(columns, 1, int(shots_.size())), high = (int(shots_.size()) + wide - 1) / wide;
  const int w = shots_[0].picture->w, h = shots_[0].picture->h, gap = 4;
  std::shared_ptr<SDL_Surface> sheet(SDL_CreateSurface(wide * (w + gap) - gap, high * (h + gap) - gap, SDL_PIXELFORMAT_XRGB8888), SDL_DestroySurface);
  if (!sheet) return false;
  SDL_FillSurfaceRect(sheet.get(), nullptr, 0);
  for (size_t i = 0; i < shots_.size(); ++i) {
    const SDL_Rect to{int(i) % wide * (w + gap), int(i) / wide * (h + gap), w, h};
    SDL_BlitSurface(shots_[i].picture.get(), nullptr, sheet.get(), &to);
  }
  // The number of the frame and its time, in SDL's own small letters.
  if (SDL_Renderer* pen = SDL_CreateSoftwareRenderer(sheet.get())) {
    constexpr float size = 2;
    SDL_SetRenderScale(pen, size, size);
    for (size_t i = 0; i < shots_.size(); ++i) {
      const float x = float(int(i) % wide * (w + gap)) / size + 3, y = float(int(i) / wide * (h + gap)) / size + 3;
      const SDL_FRect back{x - 2, y - 2, float(shots_[i].label.size()) * SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE + 4, SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE + 4};
      SDL_SetRenderDrawColor(pen, 0, 0, 0, 255);
      SDL_RenderFillRect(pen, &back);
      SDL_SetRenderDrawColor(pen, 255, 230, 120, 255);
      SDL_RenderDebugText(pen, x, y, shots_[i].label.c_str());
    }
    SDL_RenderPresent(pen);
    SDL_DestroyRenderer(pen);
  }
  const bool saved = SDL_SavePNG(sheet.get(), path.c_str());
  SDL_Log(saved ? "Saved film %s, %d moments" : "Film failed: %s (%d)", saved ? path.c_str() : SDL_GetError(), int(shots_.size()));
  return saved;
}

}  // namespace cave
