/*
 * vibe-player
 * list/src/line_editor.cpp
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "line_editor.h"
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

std::string LineEditor::take()
{
    std::string line = text_;
    if (!line.empty() && (lines_.empty() || lines_.back() != line))
    {
        lines_.push_back(line);
    }
    clear();
    return line;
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
    // Leave a column for the cursor behind the last character
    size_t start = 0;
    while (start < cursor_ && DisplayWidth(text_.substr(start, cursor_ - start)) >= columns)
    {
        start = after(start);
    }
    return {FitToColumns(text_.substr(start), columns, ""), DisplayWidth(text_.substr(start, cursor_ - start))};
}
