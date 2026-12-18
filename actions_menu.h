#pragma once
#include <deque>
#include "popups.h"

// Let Windows track submenus, focus, shortcuts and screen edges. Only the
// visual rows are custom drawn. The deque keeps item data stable while open.
struct ActionsMenu : PopupStyle {
    struct Row {
        ActionsMenu *owner;
        wstring name, shortcut, glyph;
        UINT swatch;
        bool selected, submenu;
    };
    std::deque<Row> rows;
    HMENU root;
    ActionsMenu(Palette palette, UINT scale) : PopupStyle(palette, scale), root(makeMenu()) {}
    ~ActionsMenu() {
        if (root)
            DestroyMenu(root);
    }
    HMENU makeMenu() {
        HMENU m = CreatePopupMenu();
        MENUINFO info{sizeof(info)};
        info.fMask = MIM_BACKGROUND | MIM_STYLE;
        info.hbrBack = surface;
        info.dwStyle = MNS_NOCHECK;
        SetMenuInfo(m, &info);
        return m;
    }
    void add(HMENU m, UINT id, LPCWSTR label, LPCWSTR glyph = L"", LPCWSTR shortcut = L"",
             bool selected = false, UINT swatch = 0, HMENU sub = nullptr) {
        auto &row = rows.emplace_back(Row{this, label, shortcut, glyph, swatch, selected, sub != nullptr});
        MENUITEMINFO item{sizeof(item)};
        item.fMask = MIIM_FTYPE | MIIM_DATA | MIIM_ID | MIIM_STATE | MIIM_STRING;
        item.fType = MFT_OWNERDRAW;
        item.fState = selected ? MFS_CHECKED : MFS_ENABLED;
        if (row.name.empty())
            item.fState = MFS_DISABLED;
        if (sub) {
            item.fMask |= MIIM_SUBMENU;
            item.hSubMenu = sub;
        }
        item.wID = id;
        item.dwTypeData = row.name.data();
        item.dwItemData = reinterpret_cast<ULONG_PTR>(&row);
        InsertMenuItem(m, UINT(-1), TRUE, &item);
    }
    HMENU branch(LPCWSTR name, LPCWSTR symbol, LPCWSTR value = L"", HMENU parent = nullptr) {
        auto sub = makeMenu();
        add(parent ? parent : root, 0, name, symbol, value, false, 0, sub);
        return sub;
    }
    void separator() { add(root, 0, L""); }
    static void measure(MEASUREITEMSTRUCT &d) {
        auto &row = *reinterpret_cast<Row *>(d.itemData);
        d.itemWidth = row.owner->px(264);
        d.itemHeight = row.owner->px(row.name.empty() ? 11 : 36);
    }
    void draw(HDC dc, RECT r, const Row &row, bool hot) {
        FillRect(dc, &r, surface);
        if (row.name.empty()) {
            int mid = (r.top + r.bottom) / 2;
            box(dc, {r.left + px(14), mid, r.right - px(14), mid + px(1)}, c.hover);
            return;
        }
        if (hot)
            box(dc, {r.left + px(4), r.top + px(1), r.right - px(4), r.bottom - px(1)}, c.hover, 8);
        RECT symbol{r.left + px(9), r.top, r.left + px(41), r.bottom};
        if (row.swatch) {
            int x = (symbol.left + symbol.right) / 2, y = (r.top + r.bottom) / 2;
            box(dc, {x - px(7), y - px(7), x + px(7), y + px(7)}, row.swatch, 7,
                hot ? c.hover : c.panel);
        } else {
            text(dc, symbol, row.glyph, icon, hot || row.selected ? c.accent : c.secondary, DT_CENTER);
        }
        if (row.submenu) {
            int half = px(6);
            UiSurface arrow;
            if (arrow.create(half, 2 * half)) {
                UINT bg = hot ? c.hover : c.panel;
                // The 45-degree edges cover half of each diagonal pixel.
                UINT edge = (c.text & bg) + (((c.text ^ bg) & 0xfefefe) >> 1);
                for (int y = 0; y < 2 * half; ++y) {
                    int end = std::min(y, 2 * half - 1 - y);
                    auto line = arrow.pixels + y * half;
                    std::fill(line, line + end, c.text);
                    line[end] = edge;
                    std::fill(line + end + 1, line + half, bg);
                }
                BitBlt(dc, r.right - px(17), (r.top + r.bottom) / 2 - half,
                       half, 2 * half, arrow.dc, 0, 0, SRCCOPY);
            }
        }
        int right = r.right - px(row.submenu ? 32 : 16);
        SIZE hint{};
        auto previous = SelectObject(dc, captionFont);
        GetTextExtentPoint32W(dc, row.shortcut.c_str(), int(row.shortcut.size()), &hint);
        SelectObject(dc, previous);
        int reserve = row.selected ? px(26) : row.shortcut.empty() ? 0 : hint.cx + px(14);
        text(dc, {r.left + px(45), r.top, right - reserve, r.bottom}, row.name, body, c.text);
        if (row.selected)
            text(dc, {right - px(22), r.top, right, r.bottom}, L"\uE73E", icon, c.accent, DT_RIGHT);
        else if (!row.shortcut.empty())
            text(dc, {right - reserve, r.top, right, r.bottom}, row.shortcut, captionFont, c.secondary,
                 DT_RIGHT);
    }
    static void render(const DRAWITEMSTRUCT &d) {
        auto &row = *reinterpret_cast<Row *>(d.itemData);
        row.owner->draw(d.hDC, d.rcItem, row, (d.itemState & ODS_SELECTED) != 0);
        // Windows paints its own small arrow after WM_DRAWITEM on this DC.
        if (row.submenu)
            ExcludeClipRect(d.hDC, d.rcItem.right - row.owner->px(30), d.rcItem.top,
                            d.rcItem.right, d.rcItem.bottom);
    }
};
