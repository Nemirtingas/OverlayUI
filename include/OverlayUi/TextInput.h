#pragma once

namespace OverlayUi
{
// Implemented by TextBox, SearchBox and MultilineTextBox. UI queue only.
class TextInput_t
{
  public:
    virtual ~TextInput_t() = default;
    // Clears the editor and its writable TwoWay text binding on its next draw.
    // Safe before the first draw and while the editor is focused or deactivated.
    virtual void Clear() = 0;
};
} // namespace OverlayUi
