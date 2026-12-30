// SPDX-License-Identifier: MIT
#pragma once

#include "winui/render/Text.hpp"

namespace ui::detail
{

// Gives `style`, a theme's, a font size of the control's own. The theme's line height only fits the theme's size.
inline void set_font_size(TextStyle& style, float size)
{
    if (style.font_size != size)
    {
        style.font_size   = size;
        style.line_height = 0.0f;
    }
}

} // namespace ui::detail
