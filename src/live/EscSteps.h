#pragma once
// What one press of Esc takes back: exactly one step, the innermost first. LiveEditor::EscKey is the only reader of the
// key in the level view.

namespace cave {

enum class EscStep { Nothing, Drag, Shape, GameView, Tool, Point, Selection };

struct EscState {
  bool taken = false;      // a popup, a text field, another window or the flying camera uses this press
  bool drag = false;       // something is being dragged with the mouse
  bool shape = false;      // half made: the points of a tunnel, the first room of a passage, measured points, an outline
  bool gameView = false;
  bool tool = false;       // any tool but Select
  bool point = false;      // a part of the selected thing
  bool selection = false;
};

constexpr EscStep NextEsc(const EscState& s)
{
  if (s.drag) return EscStep::Drag;  // first: a drag owns the mouse, whatever window it began in
  if (s.taken) return EscStep::Nothing;
  if (s.shape) return EscStep::Shape;
  if (s.gameView) return EscStep::GameView;
  if (s.tool) return EscStep::Tool;
  if (s.point) return EscStep::Point;
  return s.selection ? EscStep::Selection : EscStep::Nothing;
}

}  // namespace cave
