/*
 * vibe-player
 * list/src/line_editor.h
 *
 * The line that the user types in the chat, with a cursor and earlier lines.
 *
 * Copyright (c) 2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#ifndef LINE_EDITOR_H
#define LINE_EDITOR_H

#include <cstddef>
#include <string>
#include <vector>

class LineEditor
{
public:
    const std::string &text() const { return text_; }

    // At the cursor. The text must be valid UTF-8.
    void type(const std::string &text);
    void eraseBefore();
    void eraseAfter();
    void clear();

    void left();
    void right();
    void home() { cursor_ = 0; }
    void end() { cursor_ = text_.size(); }

    // Empties the line and returns what was on it, which it remembers unless told not to
    std::string take(bool remember = true);
    // Starts with these lines to go back to, the oldest first
    void remember(std::vector<std::string> lines);
    // Go through the remembered lines. After the last comes what was being typed.
    void earlier();
    void later();

    // The part of the line that fits in some columns and has the cursor in it
    struct View
    {
        std::string text;
        size_t cursor_column = 0;
    };
    View view(size_t columns) const;

private:
    size_t before(size_t position) const;
    size_t after(size_t position) const;
    void show(size_t place);

    std::string text_;
    size_t cursor_ = 0; // in bytes, always between two characters
    std::vector<std::string> lines_;
    size_t place_ = 0;  // of the line shown; lines_.size() for the one being typed
    std::string typed_; // the one being typed, while another is shown
};

#endif // LINE_EDITOR_H
