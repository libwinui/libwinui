// SPDX-License-Identifier: MIT
// Names, values and order are fixed: each value is the icon font codepoint.
#pragma once

#include "winui/Macros.hpp"

#ifndef LIBWINUI_IMPORTED

#include "winui/render/IconGlyph.hpp"

namespace ui
{

// GCC's -Wshadow counts a scoped enumerator that is named like a namespace constant (ui::Cancel).
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
#endif
/// Named icons for ui::Icon, AppBarButton and anything else taking an IconSource. Each value
/// is the Segoe MDL2 Assets / Segoe Fluent Icons codepoint the symbol draws, so the enumerators
/// need no further description.
///
/// A Symbol converts implicitly to an IconSource; symbol_glyph() turns one into an IconGlyph.
///
/// Example:
/// @code
/// window.set_content(ui::CommandBar{
///     .primary = {ui::AppBarButton{.text = "Save", .icon = ui::Symbol::Save},
///                 ui::AppBarButton{.text = "Share", .icon = ui::Symbol::Share}},
/// });
///
/// const ui::Rect search_rect{8.0f, 8.0f, 16.0f, 16.0f};
/// ui::draw_icon(renderer, ui::symbol_glyph(ui::Symbol::Find, 16.0f), search_rect, theme.palette.text_fill_primary);
/// @endcode
LIBWINUI_EXPORT enum class Symbol : char32_t
{
    Previous               = 0xE100,
    Next                   = 0xE101,
    Play                   = 0xE102,
    Pause                  = 0xE103,
    Edit                   = 0xE104,
    Save                   = 0xE105,
    Clear                  = 0xE106,
    Delete                 = 0xE107,
    Remove                 = 0xE108,
    Add                    = 0xE109,
    Cancel                 = 0xE10A,
    Accept                 = 0xE10B,
    More                   = 0xE10C,
    Redo                   = 0xE10D,
    Undo                   = 0xE10E,
    Home                   = 0xE10F,
    Up                     = 0xE110,
    Forward                = 0xE111,
    Back                   = 0xE112,
    Favorite               = 0xE113,
    Camera                 = 0xE114,
    Setting                = 0xE115,
    Video                  = 0xE116,
    Sync                   = 0xE117,
    Download               = 0xE118,
    Mail                   = 0xE119,
    Find                   = 0xE11A,
    Help                   = 0xE11B,
    Upload                 = 0xE11C,
    Emoji                  = 0xE11D,
    TwoPage                = 0xE11E,
    LeaveChat              = 0xE11F,
    MailForward            = 0xE120,
    Clock                  = 0xE121,
    Send                   = 0xE122,
    Crop                   = 0xE123,
    RotateCamera           = 0xE124,
    People                 = 0xE125,
    OpenPane               = 0xE126,
    ClosePane              = 0xE127,
    World                  = 0xE128,
    Flag                   = 0xE129,
    PreviewLink            = 0xE12A,
    Globe                  = 0xE12B,
    Trim                   = 0xE12C,
    AttachCamera           = 0xE12D,
    ZoomIn                 = 0xE12E,
    Bookmarks              = 0xE12F,
    Document               = 0xE130,
    ProtectedDocument      = 0xE131,
    Page                   = 0xE132,
    Bullets                = 0xE133,
    Comment                = 0xE134,
    MailFilled             = 0xE135,
    ContactInfo            = 0xE136,
    HangUp                 = 0xE137,
    ViewAll                = 0xE138,
    MapPin                 = 0xE139,
    Phone                  = 0xE13A,
    VideoChat              = 0xE13B,
    Switch                 = 0xE13C,
    Contact                = 0xE13D,
    Rename                 = 0xE13E,
    Pin                    = 0xE141,
    MusicInfo              = 0xE142,
    Go                     = 0xE143,
    Keyboard               = 0xE144,
    DockLeft               = 0xE145,
    DockRight              = 0xE146,
    DockBottom             = 0xE147,
    Remote                 = 0xE148,
    Refresh                = 0xE149,
    Rotate                 = 0xE14A,
    Shuffle                = 0xE14B,
    List                   = 0xE14C,
    Shop                   = 0xE14D,
    SelectAll              = 0xE14E,
    Orientation            = 0xE14F,
    Import                 = 0xE150,
    ImportAll              = 0xE151,
    BrowsePhotos           = 0xE155,
    WebCam                 = 0xE156,
    Pictures               = 0xE158,
    SaveLocal              = 0xE159,
    Caption                = 0xE15A,
    Stop                   = 0xE15B,
    ShowResults            = 0xE15C,
    Volume                 = 0xE15D,
    Repair                 = 0xE15E,
    Message                = 0xE15F,
    Page2                  = 0xE160,
    CalendarDay            = 0xE161,
    CalendarWeek           = 0xE162,
    Calendar               = 0xE163,
    Character              = 0xE164,
    MailReplyAll           = 0xE165,
    Read                   = 0xE166,
    Link                   = 0xE167,
    Account                = 0xE168,
    ShowBcc                = 0xE169,
    HideBcc                = 0xE16A,
    Cut                    = 0xE16B,
    Attach                 = 0xE16C,
    Paste                  = 0xE16D,
    Filter                 = 0xE16E,
    Copy                   = 0xE16F,
    Emoji2                 = 0xE170,
    Important              = 0xE171,
    MailReply              = 0xE172,
    SlideShow              = 0xE173,
    Sort                   = 0xE174,
    Manage                 = 0xE178,
    AllApps                = 0xE179,
    DisconnectDrive        = 0xE17A,
    MapDrive               = 0xE17B,
    NewWindow              = 0xE17C,
    OpenWith               = 0xE17D,
    ContactPresence        = 0xE181,
    Priority               = 0xE182,
    GoToToday              = 0xE184,
    Font                   = 0xE185,
    FontColor              = 0xE186,
    Contact2               = 0xE187,
    Folder                 = 0xE188,
    Audio                  = 0xE189,
    Placeholder            = 0xE18A,
    View                   = 0xE18B,
    SetLockScreen          = 0xE18C,
    SetTile                = 0xE18D,
    ClosedCaption          = 0xE190,
    StopSlideShow          = 0xE191,
    Permissions            = 0xE192,
    Highlight              = 0xE193,
    DisableUpdates         = 0xE194,
    UnFavorite             = 0xE195,
    UnPin                  = 0xE196,
    OpenLocal              = 0xE197,
    Mute                   = 0xE198,
    Italic                 = 0xE199,
    Underline              = 0xE19A,
    Bold                   = 0xE19B,
    MoveToFolder           = 0xE19C,
    LikeDislike            = 0xE19D,
    Dislike                = 0xE19E,
    Like                   = 0xE19F,
    AlignRight             = 0xE1A0,
    AlignCenter            = 0xE1A1,
    AlignLeft              = 0xE1A2,
    Zoom                   = 0xE1A3,
    ZoomOut                = 0xE1A4,
    OpenFile               = 0xE1A5,
    OtherUser              = 0xE1A6,
    Admin                  = 0xE1A7,
    Street                 = 0xE1C3,
    Map                    = 0xE1C4,
    ClearSelection         = 0xE1C5,
    FontDecrease           = 0xE1C6,
    FontIncrease           = 0xE1C7,
    FontSize               = 0xE1C8,
    CellPhone              = 0xE1C9,
    ReShare                = 0xE1CA,
    Tag                    = 0xE1CB,
    RepeatOne              = 0xE1CC,
    RepeatAll              = 0xE1CD,
    OutlineStar            = 0xE1CE,
    SolidStar              = 0xE1CF,
    Calculator             = 0xE1D0,
    Directions             = 0xE1D1,
    Target                 = 0xE1D2,
    Library                = 0xE1D3,
    PhoneBook              = 0xE1D4,
    Memo                   = 0xE1D5,
    Microphone             = 0xE1D6,
    PostUpdate             = 0xE1D7,
    BackToWindow           = 0xE1D8,
    FullScreen             = 0xE1D9,
    NewFolder              = 0xE1DA,
    CalendarReply          = 0xE1DB,
    UnSyncFolder           = 0xE1DD,
    ReportHacked           = 0xE1DE,
    SyncFolder             = 0xE1DF,
    BlockContact           = 0xE1E0,
    SwitchApps             = 0xE1E1,
    AddFriend              = 0xE1E2,
    TouchPointer           = 0xE1E3,
    GoToStart              = 0xE1E4,
    ZeroBars               = 0xE1E5,
    OneBar                 = 0xE1E6,
    TwoBars                = 0xE1E7,
    ThreeBars              = 0xE1E8,
    FourBars               = 0xE1E9,
    Scan                   = 0xE294,
    Preview                = 0xE295,
    GlobalNavigationButton = 0xE700,
    Share                  = 0xE72D,
    Print                  = 0xE749,
    XboxOneConsole         = 0xE990,
};
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif

/// The glyph an icon draws for `symbol`: its codepoint at 20 DIPs, or at `size` DIPs. The family
/// is Segoe Fluent Icons; draw_icon()'s `font_family` can swap in the era's font.
LIBWINUI_EXPORT [[nodiscard]] constexpr IconGlyph symbol_glyph(Symbol symbol, float size = 20.0f)
{
    return IconGlyph{static_cast<char32_t>(symbol), "Segoe Fluent Icons", size};
}

} // namespace ui

#endif // LIBWINUI_IMPORTED
