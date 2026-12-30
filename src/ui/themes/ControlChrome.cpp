// SPDX-License-Identifier: MIT
#include "ControlChrome.hpp"

#include "winui/core/Color.hpp"
#include "winui/ui/themes/Theme.hpp"

#ifndef LIBWINUI_MODULE
#include <memory>
#endif

namespace ui::detail
{

const ControlChrome& default_control_chrome()
{
    static const ControlChrome chrome{};
    return chrome;
}

ControlChrome& edit_controls(Theme& theme)
{
    std::shared_ptr<const ControlChrome>& chrome = ControlChromeAccess::get(theme);
    if (!chrome)
    {
        chrome = std::make_shared<ControlChrome>();
    }
    else if (chrome.use_count() > 1)
    {
        chrome = std::make_shared<ControlChrome>(*chrome);
    }
    // Every record is created here, non-const, and this theme is now its only owner.
    return const_cast<ControlChrome&>(*chrome); // NOLINT(cppcoreguidelines-pro-type-const-cast)
}

Theme selected_row_theme(const Theme& theme, const Color& ink)
{
    Theme inked      = theme.with_content_colors(ink);
    inked.type.color = {}; // a heading's own color is for the page
    return inked;
}

} // namespace ui::detail
