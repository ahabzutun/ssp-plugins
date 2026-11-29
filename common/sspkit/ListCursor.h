// The selection and scroll position of a list shown kRows rows at a time (browsers, pickers).
// Plain C++, no JUCE.
#pragma once

#include <algorithm>

namespace sspkit {

struct ListCursor {
    static constexpr int kRows = 9;  // 80 + 9 * 32 = 368: above the SSP's button grid (y 379)
    int selected = 0;
    int offset = 0;  // first row shown

    // Move by delta within count entries, keeping the selection in view. A row for which
    // skip(i) is true (a header) is stepped over in the direction of travel.
    template <class Skip>
    void move(int delta, int count, Skip skip) {
        if (count <= 0) return;
        int s = std::clamp(selected + delta, 0, count - 1);
        if (skip(s)) s = std::clamp(s + (delta < 0 ? -1 : 1), 0, count - 1);
        selected = s;
        show();
    }
    void move(int delta, int count) {
        move(delta, count, [](int) { return false; });
    }

    // Select i with it in the middle of the view (a browser opening on what is loaded).
    void centre(int i) {
        selected = i;
        offset = std::max(0, selected - kRows / 2);
    }

    // Keep the old selection after the list changed (a delete): clamp it, keep the scroll if the
    // selection is still in view, else centre it.
    void keep(int i, int count) {
        selected = std::clamp(i, 0, std::max(0, count - 1));
        offset = std::clamp(offset, 0, std::max(0, selected));
        if (selected < offset || selected >= offset + kRows) offset = std::max(0, selected - kRows / 2);
    }

    // After a rescan of a folder list: clamp both, then into view (pickers).
    void clamp(int count) {
        selected = std::clamp(selected, 0, std::max(0, count - 1));
        offset = std::clamp(offset, 0, std::max(0, selected));
        show();
    }

    void reset() { selected = offset = 0; }

private:
    void show() {
        if (selected < offset) offset = selected;
        if (selected >= offset + kRows) offset = selected - kRows + 1;
    }
};

}  // namespace sspkit
