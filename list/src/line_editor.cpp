/*
 * vibe-player
 * list/src/line_editor.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "line_editor.h"
#include "chat_history.h"
#include "text_util.h"

#include <utility>

namespace
{
bool IsInsideCharacter(const std::string &text, size_t position)
{
    return position < text.size() && (static_cast<unsigned char>(text[position]) & 0xC0) == 0x80;
}
} // namespace

size_t LineEditor::before(size_t position) const
{
    if (position == 0)
    {
        return 0;
    }
    do
    {
        --position;
    } while (position > 0 && IsInsideCharacter(text_, position));
    return position;
}

size_t LineEditor::after(size_t position) const
{
    if (position >= text_.size())
    {
        return text_.size();
    }
    do
    {
        ++position;
    } while (IsInsideCharacter(text_, position));
    return position;
}

void LineEditor::type(const std::string &text)
{
    text_.insert(cursor_, text);
    cursor_ += text.size();
}

void LineEditor::eraseBefore()
{
    const size_t start = before(cursor_);
    text_.erase(start, cursor_ - start);
    cursor_ = start;
}

void LineEditor::eraseAfter()
{
    text_.erase(cursor_, after(cursor_) - cursor_);
}

void LineEditor::clear()
{
    text_.clear();
    typed_.clear();
    cursor_ = 0;
    place_ = lines_.size();
}

void LineEditor::left()
{
    cursor_ = before(cursor_);
}

void LineEditor::right()
{
    cursor_ = after(cursor_);
}

std::string LineEditor::take(bool remember)
{
    std::string line = text_;
    if (remember)
    {
        AddToHistory(lines_, line);
    }
    clear();
    return line;
}

void LineEditor::remember(std::vector<std::string> lines)
{
    lines_ = std::move(lines);
    clear();
}

void LineEditor::show(size_t place)
{
    if (place_ == lines_.size())
    {
        typed_ = text_;
    }
    place_ = place;
    text_ = place_ == lines_.size() ? typed_ : lines_[place_];
    end();
}

void LineEditor::earlier()
{
    if (place_ > 0)
    {
        show(place_ - 1);
    }
}

void LineEditor::later()
{
    if (place_ < lines_.size())
    {
        show(place_ + 1);
    }
}

LineEditor::View LineEditor::view(size_t columns) const
{
    if (columns == 0)
    {
        return {};
    }
    // Go back from the cursor as far as there is room, with a column for the cursor
    // itself. The text can be long, so measure each character only once.
    size_t start = cursor_;
    size_t width = 0;
    while (start > 0)
    {
        const size_t previous = before(start);
        const size_t wider = width + DisplayWidth(text_.substr(previous, start - previous));
        if (wider >= columns)
        {
            break;
        }
        start = previous;
        width = wider;
    }
    return {FitToColumns(text_.substr(start), columns, ""), width};
}
