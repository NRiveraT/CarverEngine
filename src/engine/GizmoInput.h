#pragma once
#include <im3d.h>

namespace cave {
// Im3d normally releases a handle in the owning gizmo's next call.
// That call never happens if the tool or the selected object disappears.
// Rebuild hover from submitted handles on up frames. A down frame needs
// the previous hover to start a drag, and the active ID throughout it.
inline void SetGizmoButton(Im3d::Context& context, bool down)
{
  context.getAppData().m_keyDown[Im3d::Mouse_Left] = down;
  if (!down) context.resetId();
}
} // namespace cave
