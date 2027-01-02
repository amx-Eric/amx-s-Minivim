#include "Editor.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "TextLayout.hpp"

namespace sjtu {

namespace {

std::string Trim(const std::string& value) {
    size_t start = 0;
    while (start < value.size() && (value[start] == ' ' || value[start] == '\t')) {
        ++start;
    }
    size_t end = value.size();
    while (end > start && (value[end - 1] == ' ' || value[end - 1] == '\t')) {
        --end;
    }
    return value.substr(start, end - start);
}

bool IsPrintableChar(char value) {
    return value >= 0x20 && value < 0x7F;
}

bool IsAsciiLetter(char value) {
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z');
}

bool SameFilePath(const std::filesystem::path& first, const std::filesystem::path& second) {
    if (first.empty() || second.empty()) {
        return false;
    }
    std::error_code ec1;
    std::error_code ec2;
    auto canonical_first = std::filesystem::weakly_canonical(first, ec1);
    auto canonical_second = std::filesystem::weakly_canonical(second, ec2);
    if (!ec1 && !ec2) {
        return canonical_first == canonical_second;
    }
    return first.lexically_normal() == second.lexically_normal();
}

std::string JoinLinesWithNewline(const std::vector<std::string>& lines) {
    std::string result;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i > 0) {
            result.push_back('\n');
        }
        result += lines[i];
    }
    return result;
}

std::vector<std::string> SplitTextByNewline(const std::string& text) {
    std::vector<std::string> result;
    std::string current;
    for (char ch : text) {
        if (ch == '\n') {
            result.push_back(current);
            current.clear();
        } else {
            current.push_back(ch);
        }
    }
    result.push_back(current);
    return result;
}

size_t FirstNonBlankGChar(const std::string& line) {
    size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) {
        ++i;
    }
    if (i < line.size()) {
        return i;
    }
    return line.empty() ? 0 : line.size() - 1;
}

size_t FirstInsertNonBlank(const std::string& line) {
    size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) {
        ++i;
    }
    return i < line.size() ? i : 0;
}

size_t FirstNonSpaceOnlyIndex(const std::string& line) {
    size_t i = 0;
    while (i < line.size() && line[i] == ' ') {
        ++i;
    }
    if (i < line.size()) {
        return i;
    }
    return line.empty() ? 0 : line.size() - 1;
}

size_t LeadingWhitespaceWidth(const std::string& line, size_t count) {
    size_t width = 0;
    for (size_t i = 0; i < count; ++i) {
        width = NextScreenColumn(width, line[i]);
    }
    return width;
}

Position ComputeVisualEndpoint(const Buffer& buffer, Position start, bool linewise, size_t size,
                               size_t desired_column) {
    size_t wanted = size == 0 ? 1 : size;
    if (linewise) {
        size_t last = buffer.GetLineCount() - 1;
        size_t extra = wanted - 1;
        size_t row = start.row_;
        if (row > last) {
            row = last;
        }
        size_t target_row = (extra >= last - row) ? last : row + extra;
        if (target_row == start.row_) {
            return start;
        }
        size_t column = RenderColumnToBufferColumn(buffer.GetLineAt(target_row), desired_column);
        return Position{target_row, column};
    }
    const auto& line = buffer.GetLineAt(start.row_);
    size_t max_col = line.size();
    size_t column = std::min(start.column_, max_col);
    size_t extra = wanted - 1;
    if (extra >= max_col - column) {
        return Position{start.row_, max_col};
    }
    return Position{start.row_, column + extra};
}

std::string DigitsOf(size_t value) {
    return std::to_string(value);
}

}

Editor::Editor(const std::filesystem::path& path) : buffer_(path), terminal_() {
    mark_snapshots_[0] = marks_;
}

void Editor::Run() {
    while (running_) {
        RefreshScreen();
        ProcessKey(terminal_.ReadKey());
    }
    terminal_.ClearScreen();
}

bool Editor::IsRunning() const noexcept {
    return running_;
}

void Editor::SyncCursorContext() {
    std::optional<Position> anchor;
    if (mode_ == Mode::Visual) {
        anchor = visual_anchor_;
    }
    window_.SetCursorContext(mode_ == Mode::Insert, anchor);
}

void Editor::RefreshScreen() {
    auto screen_size = terminal_.GetScreenSize();
    window_.Resize(screen_size);
    size_t gutter = ComputeGutterWidth(buffer_.GetLineCount(), window_.GetViewport().rows_,
                                       show_number_, show_relativenumber_);
    window_.SetGutterWidth(gutter);
    window_.EnsureCursorVisible(buffer_);
    SyncCursorContext();

    RenderState state;
    state.mode_ = mode_;
    state.command_ = command_;
    state.message_ = message_;
    state.search_input_ = search_input_;
    state.search_leader_ = search_leader_;
    state.show_number_ = show_number_;
    state.show_relativenumber_ = show_relativenumber_;
    state.has_visual_anchor_ = (mode_ == Mode::Visual || mode_ == Mode::VisualLine);
    state.visual_anchor_ = visual_anchor_;

    std::string output = renderer_.Render(buffer_, window_, state);
    terminal_.WriteOutput(output);
}

void Editor::ProcessKey(KeyEvent key, bool capture_enabled) {
    SyncCursorContext();
    if (key.IsControl('q') && mode_ != Mode::Search) {
        running_ = false;
        return;
    }

    bool user_input = capture_enabled && replay_depth_ == 0;
    if (user_input && recording_) {
        bool stop = (mode_ == Mode::Normal && normal_parser_.IsIdle() && key.IsCharacter('q'));
        if (stop) {
            normal_parser_.Reset();
            StopRecording();
            return;
        }
        recording_keys_.push_back(key);
    }

    switch (mode_) {
    case Mode::Insert:
        HandleInsert(key);
        return;
    case Mode::CommandLine:
        HandleCommandLine(key);
        return;
    case Mode::Search:
        HandleSearch(key);
        return;
    case Mode::Visual:
    case Mode::VisualLine:
        HandleVisual(key);
        return;
    case Mode::Normal:
        break;
    }

    message_.clear();
    Command command = normal_parser_.Feed(key);
    ExecuteCommand(command);
}

void Editor::ExecuteCommand(const Command& command) {
    if (command.kind_ != CommandKind::None && command.kind_ != CommandKind::VisualTextObject) {
        visual_line_object_active_ = false;
    }
    switch (command.kind_) {
    case CommandKind::None:
        return;
    case CommandKind::Motion:
        ExecuteMotionCommand(command);
        return;
    case CommandKind::OperatorMotion:
        ExecuteOperatorMotion(command);
        return;
    case CommandKind::OperatorLine:
        ExecuteOperatorLine(command);
        return;
    case CommandKind::OperatorSearch:
        ExecuteOperatorSearch(command);
        return;
    case CommandKind::Insert:
        ExecuteInsertCommand(command);
        return;
    case CommandKind::DeleteChar:
        ExecuteDeleteChar(command);
        return;
    case CommandKind::DeleteToEnd:
        ExecuteDeleteToEnd(command, false);
        return;
    case CommandKind::ChangeToEnd:
        ExecuteDeleteToEnd(command, true);
        return;
    case CommandKind::ReplaceChar:
        ExecuteReplace(command);
        return;
    case CommandKind::ToggleCase:
        ExecuteToggleCase(command);
        return;
    case CommandKind::JoinLines:
        ExecuteJoin(command);
        return;
    case CommandKind::Put:
        ExecutePut(command);
        return;
    case CommandKind::Repeat:
        ExecuteRepeat(command);
        return;
    case CommandKind::Undo:
        ExecuteUndo(command.count_);
        return;
    case CommandKind::Redo:
        ExecuteRedo(command.count_);
        return;
    case CommandKind::UndoLine:
        ExecuteUndoLine();
        return;
    case CommandKind::VisualToggle:
        ExecuteVisualToggle(command);
        return;
    case CommandKind::VisualOperator:
        ExecuteVisualOperator(command);
        return;
    case CommandKind::VisualTextObject:
        ExecuteVisualTextObject(command);
        return;
    case CommandKind::SearchStart:
        ExecuteSearchStart(command);
        return;
    case CommandKind::MarkSet:
        ExecuteMarkSet(command);
        return;
    case CommandKind::MacroRecord:
        ExecuteMacroRecord(command);
        return;
    case CommandKind::MacroPlay:
        ExecuteMacroPlay(command);
        return;
    case CommandKind::WindowScroll:
        ExecuteWindowScroll(command);
        return;
    case CommandKind::CommandLineEnter:
        mode_ = Mode::CommandLine;
        command_.clear();
        message_.clear();
        normal_parser_.Reset();
        normal_parser_.SetVisual(false);
        return;
    case CommandKind::Escape:
        if (mode_ == Mode::Visual || mode_ == Mode::VisualLine) {
            mode_ = Mode::Normal;
            normal_parser_.Reset();
            normal_parser_.SetVisual(false);
            SyncCursorContext();
            window_.SetCursor(buffer_, window_.GetCursor(), false);
        }
        return;
    }
}

MotionContext Editor::MakeMotionContext() const {
    MotionContext context;
    context.marks_ = &marks_;
    context.search_ = &search_;
    context.desired_column_ = window_.GetDesiredColumn();
    return context;
}

void Editor::ApplyStandaloneMotion(const MotionOutcome& outcome, const MotionSpec& spec) {
    (void)spec;
    switch (outcome.curswant_mode_) {
    case MotionOutcome::CurswantMode::Actual:
        window_.SetCursor(buffer_, outcome.target_, false);
        break;
    case MotionOutcome::CurswantMode::Preserve:
        window_.SetCursorKeepColumn(buffer_, outcome.target_, false);
        break;
    case MotionOutcome::CurswantMode::Sentinel:
        window_.SetCursorKeepColumn(buffer_, outcome.target_, false);
        window_.SetDesiredColumn(static_cast<size_t>(-1));
        break;
    }
}

void Editor::ExecuteMotionCommand(const Command& command) {
    if (mode_ == Mode::Visual || mode_ == Mode::VisualLine) {
        Position cursor = window_.GetCursor();
        size_t row = cursor.row_;
        size_t wanted = command.count_ == 0 ? 1 : command.count_;
        size_t last_row = buffer_.GetLineCount() - 1;
        switch (command.motion_.kind_) {
        case MotionKind::Left: {
            const auto& line = buffer_.GetLineAt(row);
            if (line.empty() || cursor.column_ == 0) {
                return;
            }
            size_t target_col = wanted >= cursor.column_ ? 0 : cursor.column_ - wanted;
            if (target_col == cursor.column_) {
                return;
            }
            window_.SetCursor(buffer_, Position{row, target_col}, true);
            return;
        }
        case MotionKind::Right: {
            const auto& line = buffer_.GetLineAt(row);
            if (line.empty() || cursor.column_ >= line.size()) {
                return;
            }
            size_t remaining = line.size() - cursor.column_;
            size_t target_col = wanted >= remaining ? line.size() : cursor.column_ + wanted;
            window_.SetCursor(buffer_, Position{row, target_col}, true);
            return;
        }
        case MotionKind::Down:
        case MotionKind::Up: {
            bool down = command.motion_.kind_ == MotionKind::Down;
            if (down && row >= last_row) {
                return;
            }
            if (!down && row == 0) {
                return;
            }
            size_t target_row;
            if (down) {
                target_row = (wanted >= last_row - row) ? last_row : row + wanted;
            } else {
                target_row = (wanted >= row) ? 0 : row - wanted;
            }
            size_t desired = window_.GetDesiredColumn();
            const auto& target_line = buffer_.GetLineAt(target_row);
            size_t column = RenderColumnToBufferColumn(target_line, desired);
            window_.SetCursorAndDesired(buffer_, Position{target_row, column}, desired, true);
            return;
        }
        case MotionKind::LineEnd: {
            if (row == last_row && wanted > 1) {
                window_.SetDesiredColumn(static_cast<size_t>(-1));
                return;
            }
            size_t target_row = (wanted - 1 >= last_row - row) ? last_row : row + (wanted - 1);
            size_t column = buffer_.GetLineAt(target_row).size();
            window_.SetCursorKeepColumn(buffer_, Position{target_row, column}, true);
            window_.SetDesiredColumn(static_cast<size_t>(-1));
            return;
        }
        default:
            break;
        }
        MotionContext context = MakeMotionContext();
        MotionOutcome outcome = ResolveMotion(buffer_, command.motion_, command.count_, command.has_count_, cursor,
                                              context, false, true);
        if (!outcome.ok_) {
            return;
        }
        switch (outcome.curswant_mode_) {
        case MotionOutcome::CurswantMode::Actual:
            window_.SetCursor(buffer_, outcome.target_, true);
            break;
        case MotionOutcome::CurswantMode::Preserve:
            window_.SetCursorKeepColumn(buffer_, outcome.target_, true);
            break;
        case MotionOutcome::CurswantMode::Sentinel:
            window_.SetCursorKeepColumn(buffer_, outcome.target_, true);
            window_.SetDesiredColumn(static_cast<size_t>(-1));
            break;
        }
        return;
    }
    MotionContext context = MakeMotionContext();
    Position cursor = window_.GetCursor();
    MotionOutcome outcome = ResolveMotion(buffer_, command.motion_, command.count_, command.has_count_, cursor,
                                          context, false);
    if (command.motion_.kind_ == MotionKind::LineEnd && !outcome.ok_) {
        window_.SetDesiredColumn(static_cast<size_t>(-1));
        return;
    }
    if (!outcome.ok_) {
        return;
    }
    ApplyStandaloneMotion(outcome, command.motion_);
}

Editor::EditRange Editor::BuildRangeFromOutcome(const MotionOutcome& outcome, Position cursor) const {
    EditRange range;
    if (!outcome.ok_) {
        return range;
    }
    if (outcome.linewise_) {
        range.ok_ = true;
        range.linewise_ = true;
        range.start_ = Position{outcome.line_start_, 0};
        range.end_ = Position{outcome.line_end_, 0};
        return range;
    }
    if (outcome.explicit_range_) {
        range.ok_ = true;
        range.linewise_ = false;
        range.start_ = outcome.char_start_;
        range.end_ = outcome.char_end_;
        return range;
    }
    if (outcome.inclusive_) {
        Position low = cursor;
        Position high = outcome.target_;
        if (PositionLess(high, low)) {
            std::swap(low, high);
        }
        Position end = NextCharPosition(buffer_, high);
        range.ok_ = true;
        range.linewise_ = false;
        range.start_ = low;
        range.end_ = end;
        return range;
    }
    Position low = cursor;
    Position high = outcome.target_;
    if (PositionLess(high, low)) {
        std::swap(low, high);
    }
    range.ok_ = true;
    range.linewise_ = false;
    range.start_ = low;
    range.end_ = high;
    return range;
}

Editor::EditRange Editor::BuildLineRange(size_t first_row, size_t last_row) const {
    EditRange range;
    size_t last = buffer_.GetLineCount() - 1;
    if (first_row > last) {
        first_row = last;
    }
    if (last_row > last) {
        last_row = last;
    }
    if (first_row > last_row) {
        std::swap(first_row, last_row);
    }
    range.ok_ = true;
    range.linewise_ = true;
    range.start_ = Position{first_row, 0};
    range.end_ = Position{last_row, 0};
    return range;
}

Editor::EditRange Editor::BuildCurrentLineRange(size_t count) const {
    size_t row = window_.GetCursor().row_;
    size_t last = buffer_.GetLineCount() - 1;
    size_t wanted = count == 0 ? 1 : count;
    if (wanted > 1 && row == last) {
        return EditRange{};
    }
    size_t extra = wanted - 1;
    size_t end_row = (extra >= last - row) ? last : row + extra;
    return BuildLineRange(row, end_row);
}

void Editor::ConvertDeleteRangeAutoLinewise(EditRange& range, bool inclusive_empty_end) const {
    if (!range.ok_ || range.linewise_ || !PositionLess(range.start_, range.end_)) {
        return;
    }
    const auto& lines = buffer_.Lines();
    if (range.start_.row_ >= lines.size() || range.start_.row_ == range.end_.row_) {
        return;
    }
    const auto& start_line = lines[range.start_.row_];
    size_t prefix = std::min(range.start_.column_, start_line.size());
    for (size_t i = 0; i < prefix; ++i) {
        if (start_line[i] != ' ' && start_line[i] != '\t') {
            return;
        }
    }
    size_t end_row = range.end_.row_;
    size_t end_column = range.end_.column_;
    if (end_column == 0 && end_row > range.start_.row_) {
        if (!inclusive_empty_end) {
            --end_row;
        }
        if (end_row >= lines.size()) {
            end_row = lines.size() - 1;
        }
        end_column = lines[end_row].size();
    } else if (end_row < lines.size()) {
        const auto& end_line = lines[end_row];
        size_t begin = std::min(end_column, end_line.size());
        for (size_t i = begin; i < end_line.size(); ++i) {
            if (end_line[i] != ' ' && end_line[i] != '\t') {
                return;
            }
        }
    } else {
        end_row = lines.size() - 1;
    }
    if (end_row > lines.size() - 1) {
        end_row = lines.size() - 1;
    }
    if (end_row < range.start_.row_) {
        end_row = range.start_.row_;
    }
    range.linewise_ = true;
    range.start_ = Position{range.start_.row_, 0};
    range.end_ = Position{end_row, 0};
}

void Editor::ExecuteOperatorMotion(const Command& command) {
    MotionContext context = MakeMotionContext();
    Position cursor = window_.GetCursor();
    MotionSpec motion = command.motion_;
    if (command.op_ == Operator::Change &&
        (motion.kind_ == MotionKind::WordForward || motion.kind_ == MotionKind::WORDForward)) {
        const auto& line = buffer_.GetLineAt(cursor.row_);
        if (!line.empty() && cursor.column_ < line.size() && line[cursor.column_] != ' ' &&
            line[cursor.column_] != '\t') {
            motion.kind_ = (motion.kind_ == MotionKind::WordForward) ? MotionKind::WordEnd : MotionKind::WORDEnd;
        }
    }
    MotionOutcome outcome = ResolveMotion(buffer_, motion, command.count_, command.has_count_, cursor,
                                          context, true);
    if (!outcome.ok_) {
        return;
    }
    EditRange range = BuildRangeFromOutcome(outcome, cursor);
    if (!range.ok_) {
        return;
    }
    if (command.op_ == Operator::Delete) {
        bool inclusive_empty_end = outcome.inclusive_ &&
                                   range.end_.column_ == 0 && range.end_.row_ > range.start_.row_;
        ConvertDeleteRangeAutoLinewise(range, inclusive_empty_end);
    }
    bool sentence_object = motion.kind_ == MotionKind::TextObject &&
                           motion.object_ == TextObjType::Sentence;
    if (sentence_object && range.ok_ && !range.linewise_ &&
        outcome.char_end_.column_ == 0 && outcome.char_end_.row_ > outcome.char_start_.row_) {
        size_t previous_row = outcome.char_end_.row_ - 1;
        range.end_ = Position{previous_row, buffer_.GetLineAt(previous_row).size()};
    }
    if (command.op_ == Operator::Yank) {
        if (outcome.explicit_range_ && !range.linewise_ && !PositionLess(range.start_, range.end_)) {
            window_.SetCursor(buffer_, range.start_, false);
        }
        if (range.linewise_) {
            size_t first = range.start_.row_;
            size_t last = range.end_.row_;
            std::vector<std::string> lines;
            for (size_t row = first; row <= last; ++row) {
                lines.push_back(buffer_.GetLineAt(row));
            }
            WriteRegister(command.reg_, true, lines);
            bool backward = PositionLess(outcome.target_, cursor);
            if (backward) {
                if (outcome.curswant_mode_ == MotionOutcome::CurswantMode::Actual) {
                    window_.SetCursor(buffer_, outcome.target_, false);
                } else if (outcome.curswant_mode_ == MotionOutcome::CurswantMode::Preserve) {
                    window_.SetCursorKeepColumn(buffer_, outcome.target_, false);
                } else {
                    window_.SetCursorKeepColumn(buffer_, outcome.target_, false);
                    window_.SetDesiredColumn(static_cast<size_t>(-1));
                }
            }
        } else {
            if (PositionLess(range.start_, range.end_)) {
                std::string text = ExtractText(range.start_, range.end_);
                WriteTextRegister(command.reg_, false, text);
                window_.SetCursor(buffer_, range.start_, false);
            }
        }
        return;
    }
    if (command.op_ == Operator::IndentRight || command.op_ == Operator::IndentLeft) {
        ApplyShift(range, command.op_ == Operator::IndentRight, command);
        return;
    }
    if (command.op_ == Operator::Delete && outcome.explicit_range_ && !range.linewise_ &&
        !PositionLess(range.start_, range.end_)) {
        window_.SetCursor(buffer_, range.start_, false);
    }
    ExecuteOperatorRange(command, range);
}

void Editor::ExecuteOperatorLine(const Command& command) {
    EditRange range = BuildCurrentLineRange(command.count_);
    if (!range.ok_) {
        return;
    }
    if (command.op_ == Operator::Yank) {
        size_t first = range.start_.row_;
        size_t last = range.end_.row_;
        std::vector<std::string> lines;
        for (size_t row = first; row <= last; ++row) {
            lines.push_back(buffer_.GetLineAt(row));
        }
        WriteRegister(command.reg_, true, lines);
        return;
    }
    if (command.op_ == Operator::IndentRight || command.op_ == Operator::IndentLeft) {
        ApplyShift(range, command.op_ == Operator::IndentRight, command);
        return;
    }
    ExecuteOperatorRange(command, range);
}

void Editor::ExecuteOperatorSearch(const Command& command) {
    mode_ = Mode::Search;
    search_input_.clear();
    search_leader_ = command.char_arg_;
    search_count_ = command.count_;
    pending_search_operator_ = true;
    pending_search_command_ = command;
    search_visual_ = false;
    search_visual_line_ = false;
    message_.clear();
    normal_parser_.Reset();
    normal_parser_.SetVisual(false);
}

void Editor::ExecuteOperatorRange(const Command& command, const EditRange& range) {
    if (!range.ok_) {
        return;
    }
    Position cursor = window_.GetCursor();
    if (command.op_ == Operator::Yank) {
        if (range.linewise_) {
            std::vector<std::string> lines;
            for (size_t row = range.start_.row_; row <= range.end_.row_; ++row) {
                lines.push_back(buffer_.GetLineAt(row));
            }
            WriteRegister(command.reg_, true, lines);
        } else if (PositionLess(range.start_, range.end_)) {
            std::string text = ExtractText(range.start_, range.end_);
            WriteTextRegister(command.reg_, false, text);
            window_.SetCursor(buffer_, range.start_, false);
        }
        return;
    }
    if (command.op_ == Operator::Delete) {
        Position restore;
        if (range.linewise_) {
            restore = Position{range.start_.row_, (cursor.row_ == range.start_.row_) ? cursor.column_ : 0};
        } else {
            restore = range.start_;
        }
        ApplyRangeDelete(range, restore, command, command.keys_, command.count_, command.has_count_);
        return;
    }
    if (command.op_ == Operator::Change) {
        if (!range.linewise_ && !PositionLess(range.start_, range.end_)) {
            EnterInsert(range.start_, true, false, cursor, command.keys_, command.count_, command.has_count_, 1,
                        false, false, 0, 0, buffer_.Lines());
            return;
        }
        Position restore;
        if (range.linewise_) {
            restore = Position{range.start_.row_, 0};
        } else {
            restore = range.start_;
        }
        ApplyRangeChange(range, restore, command, true, false, false, 0, 0);
        return;
    }
}

void Editor::ApplyRangeDelete(const EditRange& range, Position restore, const Command& command,
                              const std::vector<KeyEvent>& repeat_keys, size_t repeat_count,
                              bool repeat_has_count) {
    if (!range.ok_) {
        return;
    }
    if (!range.linewise_) {
        if (!PositionLess(range.start_, range.end_)) {
            return;
        }
        std::string text = ExtractText(range.start_, range.end_);
        WriteTextRegister(command.reg_, false, text);
        UpdateLineSnapshot(range.start_.row_, range.start_.column_);
        AdjustMarksCharDeleteRange(range.start_, range.end_);
        DeleteCharRange(range.start_, range.end_);
        CommitEdit(restore, TrailingStyle::Normal);
        window_.SetCursor(buffer_, range.start_, false);
        UpdateRepeatNormal(repeat_keys, repeat_count, repeat_has_count);
        return;
    }
    size_t first = range.start_.row_;
    size_t last = range.end_.row_;
    size_t original_count = buffer_.GetLineCount();
    if (last >= original_count) {
        last = original_count - 1;
    }
    size_t count = last - first + 1;
    std::vector<std::string> removed;
    for (size_t row = first; row <= last; ++row) {
        removed.push_back(buffer_.GetLineAt(row));
    }
    WriteRegister(command.reg_, true, removed);
    UpdateLineSnapshot(first);
    AdjustMarksDeleteLines(first, count);
    auto& lines = buffer_.Lines();
    lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(first),
                lines.begin() + static_cast<std::ptrdiff_t>(last + 1));
    if (lines.empty()) {
        lines.push_back(std::string());
    }
    TrailingStyle style = (count == original_count) ? TrailingStyle::EmptyZero : TrailingStyle::Normal;
    CommitEdit(restore, style);
    size_t new_last = lines.size() - 1;
    size_t cursor_row = (first < lines.size()) ? first : new_last;
    size_t cursor_col = FirstNonBlankGChar(lines[cursor_row]);
    window_.SetCursor(buffer_, Position{cursor_row, cursor_col}, false);
    UpdateRepeatNormal(repeat_keys, repeat_count, repeat_has_count);
}

void Editor::ApplyRangeChange(const EditRange& range, Position restore, const Command& command,
                              bool deletion_effective, bool visual_restore, bool visual_line,
                              size_t visual_size, char visual_op) {
    (void)deletion_effective;
    if (!range.ok_) {
        return;
    }
    std::vector<std::string> original_lines = buffer_.Lines();
    if (!range.linewise_) {
        bool nonempty = PositionLess(range.start_, range.end_);
        Position insert_position = range.start_;
        if (nonempty) {
            std::string text = ExtractText(range.start_, range.end_);
            WriteTextRegister(command.reg_, false, text);
            UpdateLineSnapshot(range.start_.row_, range.start_.column_);
            AdjustMarksCharDeleteRange(range.start_, range.end_);
            DeleteCharRange(range.start_, range.end_);
        }
        EnterInsert(insert_position, true, nonempty, restore, command.keys_, command.count_, command.has_count_, 1,
                    visual_restore, visual_line, visual_size, visual_op, std::move(original_lines));
        return;
    }
    size_t first = range.start_.row_;
    size_t last = range.end_.row_;
    size_t original_count = buffer_.GetLineCount();
    if (last >= original_count) {
        last = original_count - 1;
    }
    size_t count = last - first + 1;
    std::vector<std::string> removed;
    for (size_t row = first; row <= last; ++row) {
        removed.push_back(buffer_.GetLineAt(row));
    }
    WriteRegister(command.reg_, true, removed);
    UpdateLineSnapshot(first, 0);
    AdjustMarksDeleteLines(first, count);
    auto& lines = buffer_.Lines();
    lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(first),
                lines.begin() + static_cast<std::ptrdiff_t>(last + 1));
    lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(first), std::string());
    AdjustMarksInsertLines(first, 1);
    EnterInsert(Position{first, 0}, true, true, restore, command.keys_, command.count_, command.has_count_, 1,
                visual_restore, visual_line, visual_size, visual_op, std::move(original_lines));
}

void Editor::ApplyShift(const EditRange& range, bool right, const Command& command) {
    if (!range.ok_) {
        return;
    }
    size_t first_row;
    size_t last_row;
    if (range.linewise_) {
        first_row = range.start_.row_;
        last_row = range.end_.row_;
    } else {
        if (!PositionLess(range.start_, range.end_)) {
            return;
        }
        first_row = range.start_.row_;
        if (range.end_.column_ == 0) {
            if (range.end_.row_ == 0) {
                last_row = first_row;
            } else {
                last_row = range.end_.row_ - 1;
            }
        } else {
            last_row = range.end_.row_;
        }
        if (last_row < first_row) {
            last_row = first_row;
        }
    }
    size_t total = buffer_.GetLineCount();
    if (last_row >= total) {
        last_row = total - 1;
    }
    if (first_row >= total) {
        first_row = total - 1;
    }
    const auto& lines = buffer_.Lines();
    std::vector<std::pair<size_t, std::string>> changed_lines;
    for (size_t row = first_row; row <= last_row; ++row) {
        const auto& line = lines[row];
        if (line.empty()) {
            continue;
        }
        size_t leading = 0;
        while (leading < line.size() && (line[leading] == ' ' || line[leading] == '\t')) {
            ++leading;
        }
        size_t width = LeadingWhitespaceWidth(line, leading);
        std::string content = line.substr(leading);
        std::string replacement;
        if (right) {
            replacement = std::string(width + 4, ' ');
        } else {
            replacement = std::string(width >= 4 ? width - 4 : 0, ' ');
        }
        replacement += content;
        if (replacement != line) {
            changed_lines.push_back({row, std::move(replacement)});
        }
    }
    if (!changed_lines.empty()) {
        UpdateLineSnapshot(first_row, 0);
        auto& mutable_lines = buffer_.Lines();
        for (const auto& entry : changed_lines) {
            mutable_lines[entry.first] = entry.second;
        }
        CommitEdit(Position{first_row, 0}, TrailingStyle::Normal);
        UpdateRepeatNormal(command.keys_, command.count_, command.has_count_);
    }
    const auto& first_line = buffer_.GetLineAt(first_row);
    window_.SetCursor(buffer_, Position{first_row, FirstNonSpaceOnlyIndex(first_line)}, false);
}

void Editor::EnterInsert(Position position, bool allow_line_end, bool initial_effective, Position restore_position,
                         std::vector<KeyEvent> repeat_prefix, size_t repeat_count, bool repeat_has_count,
                         size_t replay_count, bool visual_flag, bool visual_line, size_t visual_size, char visual_op,
                         std::vector<std::string> original_lines) {
    mode_ = Mode::Insert;
    message_.clear();
    normal_parser_.Reset();
    normal_parser_.SetVisual(false);
    SyncCursorContext();
    window_.InvalidateVirtualColumn();
    window_.SetCursor(buffer_, position, allow_line_end);
    insert_effective_ = initial_effective;
    insert_keys_.clear();
    insert_repeat_prefix_ = std::move(repeat_prefix);
    insert_repeat_count_ = repeat_count == 0 ? 1 : repeat_count;
    insert_repeat_has_count_ = repeat_has_count;
    insert_replay_count_ = replay_count == 0 ? 1 : replay_count;
    insert_restore_position_ = restore_position;
    insert_visual_ = visual_flag;
    insert_visual_line_ = visual_line;
    insert_visual_size_ = visual_size;
    insert_visual_op_ = visual_op;
    insert_original_lines_ = std::move(original_lines);
}

void Editor::ExecuteInsertCommand(const Command& command) {
    Position cursor = window_.GetCursor();
    std::vector<std::string> original_lines = buffer_.Lines();
    const auto& line = buffer_.GetLineAt(cursor.row_);
    Position insert_position = cursor;
    Position restore = cursor;
    bool initial_effective = false;
    char entry = command.char_arg_;
    if (entry == 'i') {
        insert_position = cursor;
        restore = insert_position;
    } else if (entry == 'I') {
        insert_position = Position{cursor.row_, FirstInsertNonBlank(line)};
        restore = insert_position;
    } else if (entry == 'a') {
        if (!line.empty() && cursor.column_ < line.size()) {
            insert_position = Position{cursor.row_, cursor.column_ + 1};
        } else {
            insert_position = cursor;
        }
        restore = insert_position;
    } else if (entry == 'A') {
        insert_position = Position{cursor.row_, line.size()};
        restore = insert_position;
    } else if (entry == 'o') {
        size_t new_row = cursor.row_ + 1;
        UpdateLineSnapshotCustom(new_row, std::string(), 0);
        auto& lines = buffer_.Lines();
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(new_row), std::string());
        buffer_.TouchVersion();
        AdjustMarksInsertLines(new_row, 1);
        insert_position = Position{new_row, 0};
        restore = cursor;
        initial_effective = true;
    } else if (entry == 'O') {
        UpdateLineSnapshotCustom(cursor.row_, std::string(), 0);
        auto& lines = buffer_.Lines();
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(cursor.row_), std::string());
        buffer_.TouchVersion();
        AdjustMarksInsertLines(cursor.row_, 1);
        insert_position = Position{cursor.row_, 0};
        restore = cursor;
        initial_effective = true;
    }
    EnterInsert(insert_position, true, initial_effective, restore, command.keys_, command.count_, command.has_count_,
                command.count_, false, false, 0, 0, std::move(original_lines));
}

void Editor::HandleInsert(KeyEvent key) {
    if (key.code_ == KeyCode::Escape) {
        LeaveInsert();
        return;
    }
    ApplyInsertKey(key, true, false);
}

bool Editor::ApplyInsertKey(KeyEvent key, bool record_key, bool replaying) {
    (void)replaying;
    Position cursor = window_.GetCursor();
    size_t row = cursor.row_;
    if (key.code_ == KeyCode::Enter) {
        if (record_key) {
            insert_keys_.push_back(key);
        }
        UpdateLineSnapshot(row);
        auto& lines = buffer_.Lines();
        auto& line = lines[row];
        size_t old_length = line.size();
        size_t column = std::min(cursor.column_, line.size());
        std::string suffix = line.substr(column);
        line.resize(column);
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(row) + 1, suffix);
        buffer_.TouchVersion();
        AdjustMarksSplit(row, column, old_length);
        window_.SetCursor(buffer_, Position{row + 1, 0}, true);
        insert_effective_ = true;
        return true;
    }
    if (key.code_ == KeyCode::Backspace) {
        if (cursor.column_ > 0) {
            UpdateLineSnapshot(row);
            auto& line = buffer_.Lines()[row];
            size_t column = std::min(cursor.column_, line.size());
            if (column > 0) {
                if (record_key) {
                    insert_keys_.push_back(key);
                }
                line.erase(column - 1, 1);
                buffer_.TouchVersion();
                window_.SetCursor(buffer_, Position{row, column - 1}, true);
                insert_effective_ = true;
                return true;
            }
        } else if (row > 0) {
            if (record_key) {
                insert_keys_.push_back(key);
            }
            size_t merge_row = row - 1;
            UpdateLineSnapshot(merge_row);
            size_t old_length = buffer_.GetLineAt(merge_row).size();
            AdjustMarksJoin(merge_row, old_length);
            auto& lines = buffer_.Lines();
            lines[merge_row] += lines[row];
            lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(row));
            buffer_.TouchVersion();
            window_.SetCursor(buffer_, Position{merge_row, old_length}, true);
            insert_effective_ = true;
            return true;
        }
        return false;
    }
    if (key.code_ == KeyCode::Delete) {
        const auto& line = buffer_.GetLineAt(row);
        size_t line_length = line.size();
        size_t column = std::min(cursor.column_, line_length);
        if (column < line_length) {
            if (record_key) {
                insert_keys_.push_back(key);
            }
            UpdateLineSnapshot(row);
            buffer_.Lines()[row].erase(column, 1);
            buffer_.TouchVersion();
            window_.SetCursor(buffer_, Position{row, column}, true);
            insert_effective_ = true;
            return true;
        }
        if (row + 1 < buffer_.GetLineCount()) {
            if (record_key) {
                insert_keys_.push_back(key);
            }
            UpdateLineSnapshot(row);
            AdjustMarksJoin(row, line_length);
            auto& lines = buffer_.Lines();
            lines[row] += lines[row + 1];
            lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(row + 1));
            buffer_.TouchVersion();
            window_.SetCursor(buffer_, Position{row, column}, true);
            insert_effective_ = true;
            return true;
        }
        return false;
    }
    if (key.code_ == KeyCode::Character) {
        char value = key.value_;
        if (value == '\t' || IsPrintableChar(value)) {
            if (record_key) {
                insert_keys_.push_back(key);
            }
            UpdateLineSnapshot(row);
            auto& line = buffer_.Lines()[row];
            size_t column = std::min(cursor.column_, line.size());
            line.insert(line.begin() + static_cast<std::ptrdiff_t>(column), value);
            buffer_.TouchVersion();
            window_.SetCursor(buffer_, Position{row, column + 1}, true);
            insert_effective_ = true;
            return true;
        }
    }
    return false;
}

void Editor::LeaveInsert() {
    if (insert_replay_count_ > 1 && !insert_keys_.empty()) {
        for (size_t repeat = 1; repeat < insert_replay_count_; ++repeat) {
            for (const auto& key : insert_keys_) {
                ApplyInsertKey(key, false, true);
            }
        }
    }
    Position cursor = window_.GetCursor();
    if (cursor.column_ > 0) {
        cursor.column_--;
    }
    mode_ = Mode::Normal;
    normal_parser_.Reset();
    normal_parser_.SetVisual(false);
    SyncCursorContext();
    window_.InvalidateVirtualColumn();
    window_.SetCursor(buffer_, cursor, false);
    if (insert_effective_) {
        CommitEdit(insert_restore_position_, TrailingStyle::Normal);
    }
    bool net_changed = insert_original_lines_ != buffer_.Lines();
    if (insert_visual_) {
        if (insert_effective_ && net_changed) {
            UpdateRepeatVisual(insert_visual_line_, insert_visual_size_, insert_visual_op_, insert_keys_);
        }
    } else if (insert_effective_ && net_changed) {
        std::vector<KeyEvent> keys = insert_repeat_prefix_;
        for (const auto& key : insert_keys_) {
            keys.push_back(key);
        }
        keys.push_back(KeyEvent{KeyCode::Escape, 0});
        UpdateRepeatNormal(keys, insert_repeat_count_, insert_repeat_has_count_);
    }
    insert_effective_ = false;
    insert_keys_.clear();
    insert_repeat_prefix_.clear();
    insert_repeat_count_ = 1;
    insert_repeat_has_count_ = false;
    insert_replay_count_ = 1;
    insert_visual_ = false;
    insert_visual_line_ = false;
    insert_visual_size_ = 0;
    insert_visual_op_ = 0;
    insert_original_lines_.clear();
}

void Editor::ExecuteDeleteChar(const Command& command) {
    Position cursor = window_.GetCursor();
    size_t row = cursor.row_;
    const auto& line = buffer_.GetLineAt(row);
    size_t line_length = line.size();
    if (command.char_arg_ == 'x') {
        if (line_length == 0) {
            return;
        }
        size_t count = command.count_;
        if (count == 0) {
            count = 1;
        }
        size_t remaining = line_length - cursor.column_;
        if (count > remaining) {
            count = remaining;
        }
        if (count == 0) {
            return;
        }
        std::string deleted = line.substr(cursor.column_, count);
        WriteTextRegister(command.reg_, false, deleted);
        UpdateLineSnapshot(row);
        buffer_.Lines()[row].erase(cursor.column_, count);
        CommitEdit(cursor, TrailingStyle::Normal);
        size_t new_length = buffer_.GetLineAt(row).size();
        size_t new_column;
        if (cursor.column_ + count < line_length) {
            new_column = cursor.column_;
        } else {
            new_column = new_length > 0 ? new_length - 1 : 0;
        }
        window_.SetCursor(buffer_, Position{row, new_column}, false);
        UpdateRepeatNormal(command.keys_, command.count_, command.has_count_);
        return;
    }
    if (cursor.column_ == 0 || line_length == 0) {
        return;
    }
    size_t count = command.count_;
    if (count == 0) {
        count = 1;
    }
    if (count > cursor.column_) {
        count = cursor.column_;
    }
    if (count == 0) {
        return;
    }
    size_t start_column = cursor.column_ - count;
    std::string deleted = line.substr(start_column, count);
    WriteTextRegister(command.reg_, false, deleted);
    UpdateLineSnapshot(row, start_column);
    buffer_.Lines()[row].erase(start_column, count);
    Position restore{row, start_column};
    CommitEdit(restore, TrailingStyle::Normal);
    window_.SetCursor(buffer_, restore, false);
    UpdateRepeatNormal(command.keys_, command.count_, command.has_count_);
}

void Editor::ExecuteDeleteToEnd(const Command& command, bool change) {
    Position cursor = window_.GetCursor();
    size_t row = cursor.row_;
    size_t last_row = buffer_.GetLineCount() - 1;
    size_t count = command.count_;
    if (count == 0) {
        count = 1;
    }
    if (count > 1 && row == last_row) {
        return;
    }
    size_t extra = count - 1;
    size_t target_row = (extra >= last_row - row) ? last_row : row + extra;
    size_t target_length = buffer_.GetLineAt(target_row).size();
    EditRange range;
    range.ok_ = true;
    range.linewise_ = false;
    range.start_ = cursor;
    range.end_ = (target_row == row) ? Position{row, target_length} : Position{target_row, target_length};
    if (!PositionLess(range.start_, range.end_)) {
        if (change) {
            EnterInsert(cursor, true, false, cursor, command.keys_, command.count_, command.has_count_, 1,
                        false, false, 0, 0, buffer_.Lines());
        }
        return;
    }
    if (change) {
        ApplyRangeChange(range, cursor, command, true, false, false, 0, 0);
    } else {
        ConvertDeleteRangeAutoLinewise(range, true);
        ApplyRangeDelete(range, cursor, command, command.keys_, command.count_, command.has_count_);
    }
}

void Editor::ExecuteReplace(const Command& command) {
    Position cursor = window_.GetCursor();
    size_t row = cursor.row_;
    const auto& line = buffer_.GetLineAt(row);
    size_t line_length = line.size();
    if (line_length == 0) {
        return;
    }
    char replacement = command.char_arg_;
    if (replacement != '\t' && !IsPrintableChar(replacement)) {
        return;
    }
    size_t count = command.count_;
    if (count == 0) {
        count = 1;
    }
    if (line_length - cursor.column_ < count) {
        return;
    }
    bool changed = false;
    auto& mutable_line = buffer_.Lines()[row];
    for (size_t i = 0; i < count; ++i) {
        if (mutable_line[cursor.column_ + i] != replacement) {
            changed = true;
        }
    }
    UpdateLineSnapshot(row);
    for (size_t i = 0; i < count; ++i) {
        mutable_line[cursor.column_ + i] = replacement;
    }
    CommitEdit(cursor, TrailingStyle::Normal);
    window_.SetCursor(buffer_, Position{row, cursor.column_ + count - 1}, false);
    if (changed) {
        UpdateRepeatNormal(command.keys_, command.count_, command.has_count_);
    }
}

void Editor::ExecuteToggleCase(const Command& command) {
    Position cursor = window_.GetCursor();
    size_t row = cursor.row_;
    const auto& line = buffer_.GetLineAt(row);
    size_t line_length = line.size();
    if (line_length == 0) {
        return;
    }
    size_t count = command.count_;
    if (count == 0) {
        count = 1;
    }
    size_t end_column = (count >= line_length - cursor.column_) ? line_length : cursor.column_ + count;
    bool any_letter = false;
    for (size_t i = cursor.column_; i < end_column; ++i) {
        if (IsAsciiLetter(line[i])) {
            any_letter = true;
            break;
        }
    }
    if (any_letter) {
        UpdateLineSnapshot(row);
        auto& mutable_line = buffer_.Lines()[row];
        for (size_t i = cursor.column_; i < end_column; ++i) {
            char ch = mutable_line[i];
            if (ch >= 'a' && ch <= 'z') {
                mutable_line[i] = static_cast<char>(ch - 'a' + 'A');
            } else if (ch >= 'A' && ch <= 'Z') {
                mutable_line[i] = static_cast<char>(ch - 'A' + 'a');
            }
        }
        CommitEdit(cursor, TrailingStyle::Normal);
        UpdateRepeatNormal(command.keys_, command.count_, command.has_count_);
    }
    size_t new_column = (end_column < line_length) ? end_column : line_length - 1;
    window_.SetCursor(buffer_, Position{row, new_column}, false);
}

void Editor::ExecuteJoin(const Command& command) {
    Position cursor = window_.GetCursor();
    size_t row = cursor.row_;
    size_t total = buffer_.GetLineCount();
    if (row + 1 >= total) {
        return;
    }
    size_t count = command.count_;
    if (count == 0) {
        count = 1;
    }
    size_t lines_to_merge = std::max<size_t>(2, count);
    size_t available = total - row;
    if (lines_to_merge > available) {
        lines_to_merge = available;
    }
    if (lines_to_merge < 2) {
        return;
    }
    UpdateLineSnapshot(row);
    auto& lines = buffer_.Lines();
    std::string accumulated = lines[row];
    size_t last_start = 0;
    struct JoinedRowInfo {
        size_t leading = 0;
        size_t content_start = 0;
        bool has_content = false;
        bool added_space = false;
    };
    std::vector<JoinedRowInfo> joined_info;
    for (size_t index = row + 1; index < row + lines_to_merge; ++index) {
        const std::string next = lines[index];
        size_t position = 0;
        while (position < next.size() && (next[position] == ' ' || next[position] == '	')) {
            ++position;
        }
        std::string stripped = next.substr(position);
        size_t join_start = accumulated.size();
        JoinedRowInfo info;
        info.leading = position;
        info.has_content = !stripped.empty();
        if (!stripped.empty()) {
            if (!accumulated.empty() && accumulated.back() != ' ' && accumulated.back() != '	' && stripped[0] != ')') {
                accumulated.push_back(' ');
                info.added_space = true;
            }
            info.content_start = accumulated.size();
            accumulated += stripped;
        } else {
            info.content_start = accumulated.size();
        }
        joined_info.push_back(info);
        last_start = join_start;
    }
    size_t removed = lines_to_merge - 1;
    size_t last_merged = row + lines_to_merge - 1;
    for (auto& mark : marks_) {
        if (!mark.has_value()) {
            continue;
        }
        if (mark->row_ > row && mark->row_ <= last_merged) {
            const JoinedRowInfo& info = joined_info[mark->row_ - (row + 1)];
            if (!info.has_content) {
                mark->column_ = info.content_start;
            } else if (mark->column_ < info.leading) {
                mark->column_ = info.added_space ? info.content_start - 1 : info.content_start;
            } else {
                mark->column_ = info.content_start + (mark->column_ - info.leading);
            }
            mark->row_ = row;
        } else if (mark->row_ > last_merged) {
            mark->row_ -= removed;
        }
    }
    lines[row] = accumulated;
    lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(row + 1),
                lines.begin() + static_cast<std::ptrdiff_t>(row + lines_to_merge));
    CommitEdit(cursor, TrailingStyle::Normal);
    size_t final_length = accumulated.size();
    size_t new_column = final_length > 0 ? std::min(last_start, final_length - 1) : 0;
    window_.SetCursor(buffer_, Position{row, new_column}, false);
    UpdateRepeatNormal(command.keys_, command.count_, command.has_count_);
}

void Editor::ExecutePut(const Command& command) {
    const Register* reg = (command.reg_ >= 0 && command.reg_ < 26) ? &registers_[command.reg_] : &unnamed_;
    if (reg == nullptr || reg->kind_ == Register::Kind::Empty) {
        return;
    }
    if (reg->kind_ == Register::Kind::Macro) {
        std::string macro_text = MacroRegisterText(reg->keys_);
        if (macro_text.empty()) {
            return;
        }
        Register converted;
        converted.kind_ = Register::Kind::Text;
        converted.linewise_ = false;
        converted.lines_ = SplitTextLines(macro_text);
        Register* mutable_reg = (command.reg_ >= 0 && command.reg_ < 26) ? &registers_[command.reg_] : &unnamed_;
        Register saved = *mutable_reg;
        *mutable_reg = converted;
        ExecutePut(command);
        *mutable_reg = saved;
        return;
    }
    size_t count = command.count_;
    if (count == 0) {
        count = 1;
    }
    Position cursor = window_.GetCursor();
    size_t row = cursor.row_;
    if (reg->linewise_) {
        std::vector<std::string> block;
        for (size_t repetition = 0; repetition < count; ++repetition) {
            for (const auto& line : reg->lines_) {
                block.push_back(line);
            }
        }
        if (block.empty()) {
            return;
        }
        size_t insert_row = (command.char_arg_ == 'P') ? row : row + 1;
        auto& lines = buffer_.Lines();
        size_t at = std::min(insert_row, lines.size());
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(at), block.begin(), block.end());
        AdjustMarksInsertLines(at, block.size());
        CommitEdit(cursor, TrailingStyle::Normal);
        size_t first_row = at;
        size_t first_col = FirstNonBlankGChar(block[0]);
        window_.SetCursor(buffer_, Position{first_row, first_col}, false);
        UpdateRepeatNormal(command.keys_, command.count_, command.has_count_);
        return;
    }
    std::string text = JoinLinesWithNewline(reg->lines_);
    if (text.empty()) {
        return;
    }
    std::string repeated;
    for (size_t repetition = 0; repetition < count; ++repetition) {
        repeated += text;
    }
    auto segments = SplitTextByNewline(repeated);
    const auto& line = buffer_.GetLineAt(row);
    size_t insert_column;
    if (command.char_arg_ == 'P') {
        insert_column = std::min(cursor.column_, line.size());
    } else {
        insert_column = line.empty() ? 0 : std::min(cursor.column_ + 1, line.size());
    }
    UpdateLineSnapshot(row);
    auto& lines = buffer_.Lines();
    if (segments.size() == 1) {
        std::string prefix = line.substr(0, insert_column);
        std::string suffix = line.substr(insert_column);
        lines[row] = prefix + segments[0] + suffix;
        size_t new_column = segments[0].empty() ? insert_column : insert_column + segments[0].size() - 1;
        CommitEdit(cursor, TrailingStyle::Normal);
        window_.SetCursor(buffer_, Position{row, new_column}, false);
    } else {
        std::string prefix = line.substr(0, insert_column);
        std::string suffix = line.substr(insert_column);
        lines[row] = prefix + segments[0];
        std::vector<std::string> new_rows;
        for (size_t i = 1; i + 1 < segments.size(); ++i) {
            new_rows.push_back(segments[i]);
        }
        new_rows.push_back(segments.back() + suffix);
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(row + 1), new_rows.begin(), new_rows.end());
        AdjustMarksInsertRowsAfter(row, new_rows.size());
        std::string last_segment = segments.back();
        CommitEdit(cursor, TrailingStyle::Normal);
        size_t last_row = row + new_rows.size();
        size_t new_column = last_segment.empty() ? 0 : last_segment.size() - 1;
        window_.SetCursor(buffer_, Position{last_row, new_column}, false);
    }
    UpdateRepeatNormal(command.keys_, command.count_, command.has_count_);
}

void Editor::ExecuteRepeat(const Command& command) {
    if (!repeat_.valid_) {
        return;
    }
    if (!repeat_.is_visual_) {
        std::vector<KeyEvent> sequence;
        bool explicit_count = command.has_count_;
        bool add_count = explicit_count || repeat_.has_count_;
        size_t count = explicit_count ? command.count_ : repeat_.count_;
        if (add_count) {
            std::string digits = DigitsOf(count);
            for (char ch : digits) {
                sequence.push_back(KeyEvent::Character(ch));
            }
        }
        for (const auto& key : repeat_.keys_) {
            sequence.push_back(key);
        }
        FeedKeysInternal(sequence);
        return;
    }
    ReplayVisualRepeat(repeat_);
}

void Editor::ReplayVisualRepeat(const RepeatRecord& record) {
    RepeatRecord saved = record;
    VisualInfo saved_last_visual = last_visual_;
    size_t new_size = saved.visual_size_ == 0 ? 1 : saved.visual_size_;
    Position start = window_.GetCursor();
    if (saved.visual_op_ == 'c') {
        Position active = ComputeVisualEndpoint(buffer_, start, saved.visual_line_, new_size,
                                                window_.GetDesiredColumn());
        ++replay_depth_;
        mode_ = saved.visual_line_ ? Mode::VisualLine : Mode::Visual;
        normal_parser_.Reset();
        normal_parser_.SetVisual(true);
        visual_anchor_ = start;
        SyncCursorContext();
        window_.SetCursor(buffer_, active, true);
        Command fake;
        fake.kind_ = CommandKind::VisualOperator;
        fake.char_arg_ = 'c';
        fake.op_ = Operator::Change;
        ExecuteVisualOperator(fake);
        if (mode_ == Mode::Insert) {
            for (const auto& key : saved.visual_insert_keys_) {
                if (!running_) {
                    break;
                }
                ProcessKey(key, false);
            }
            if (running_ && mode_ == Mode::Insert) {
                ProcessKey(KeyEvent{KeyCode::Escape, 0}, false);
            }
        }
        --replay_depth_;
        repeat_ = saved;
        last_visual_ = saved_last_visual;
        return;
    }
    ++replay_depth_;
    Position active = ComputeVisualEndpoint(buffer_, start, saved.visual_line_, new_size,
                                            window_.GetDesiredColumn());
    ApplyVisualSelectionOperator(saved.visual_op_, saved.visual_line_, start, active, -1, true);
    --replay_depth_;
    repeat_ = saved;
    last_visual_ = saved_last_visual;
}

void Editor::FeedKeysInternal(const std::vector<KeyEvent>& keys) {
    ++replay_depth_;
    for (const auto& key : keys) {
        if (!running_) {
            break;
        }
        ProcessKey(key, false);
    }
    --replay_depth_;
}

void Editor::ExecuteUndo(size_t count) {
    if (macro_playback_active_) {
        FlushGroup();
    }
    auto restore = buffer_.Undo(count == 0 ? 1 : count);
    if (!restore.has_value()) {
        Position cursor = window_.GetCursor();
        window_.SetDesiredColumn(window_.CursorVirtualColumn(buffer_));
        return;
    }
    RestoreMarksForCurrent();
    window_.SetCursor(buffer_, *restore, false);
}

void Editor::ExecuteRedo(size_t count) {
    if (macro_playback_active_) {
        FlushGroup();
    }
    auto restore = buffer_.Redo(count == 0 ? 1 : count);
    if (!restore.has_value()) {
        Position cursor = window_.GetCursor();
        window_.SetDesiredColumn(window_.CursorVirtualColumn(buffer_));
        return;
    }
    RestoreMarksForCurrent();
    window_.SetCursor(buffer_, *restore, false);
}

void Editor::ExecuteUndoLine() {
    if (!line_snapshot_.valid_) {
        Position cursor = window_.GetCursor();
        window_.SetDesiredColumn(window_.CursorVirtualColumn(buffer_));
        return;
    }
    if (macro_playback_active_) {
        FlushGroup();
    }
    size_t target = std::min(line_snapshot_.row_, buffer_.GetLineCount() - 1);
    std::string old_content = line_snapshot_.content_;
    size_t old_column = line_snapshot_.column_;
    Position pre_cursor = window_.GetCursor();
    std::string current_content = buffer_.GetLineAt(target);
    size_t next_snapshot_column = (pre_cursor.row_ == target) ? pre_cursor.column_ : line_snapshot_.column_;
    line_snapshot_.valid_ = true;
    line_snapshot_.row_ = target;
    line_snapshot_.content_ = current_content;
    line_snapshot_.column_ = next_snapshot_column;
    buffer_.Lines()[target] = old_content;
    CommitEdit(pre_cursor, TrailingStyle::Normal);
    window_.SetCursor(buffer_, Position{target, old_column}, false);
}

void Editor::ExecuteWindowScroll(const Command& command) {
    Position cursor = window_.GetCursor();
    size_t last = buffer_.GetLineCount() - 1;
    size_t rows = window_.GetViewport().rows_;
    if (rows == 0) {
        rows = 1;
    }
    size_t top = window_.GetViewport().top_;
    size_t count = command.count_;
    if (count == 0) {
        count = 1;
    }
    auto protect_cursor = [&](size_t new_top) {
        window_.SetViewportTop(buffer_, new_top);
        size_t actual_top = window_.GetViewport().top_;
        size_t bottom = actual_top + rows - 1;
        if (bottom > last || bottom < actual_top) {
            bottom = last;
        }
        Position current = window_.GetCursor();
        size_t saved_desired = window_.GetDesiredColumn();
        if (current.row_ < actual_top) {
            current.row_ = actual_top;
            current.column_ = window_.ColumnFromDesired(buffer_, current.row_);
            window_.SetCursorAndDesired(buffer_, current, saved_desired, false);
        } else if (current.row_ > bottom) {
            current.row_ = bottom;
            current.column_ = window_.ColumnFromDesired(buffer_, current.row_);
            window_.SetCursorAndDesired(buffer_, current, saved_desired, false);
        }
    };
    switch (command.scroll_) {
    case ScrollKind::ZTop:
        if (command.has_count_) {
            size_t target = command.count_ == 0 ? 0 : std::min(command.count_ - 1, last);
            size_t desired = window_.GetDesiredColumn();
            size_t column = window_.ColumnFromDesired(buffer_, target);
            window_.SetCursorAndDesired(buffer_, Position{target, column}, desired, false);
            cursor = window_.GetCursor();
        }
        window_.SetViewportTop(buffer_, cursor.row_);
        return;
    case ScrollKind::ZCenter: {
        if (command.has_count_) {
            size_t target = command.count_ == 0 ? 0 : std::min(command.count_ - 1, last);
            size_t desired = window_.GetDesiredColumn();
            size_t column = window_.ColumnFromDesired(buffer_, target);
            window_.SetCursorAndDesired(buffer_, Position{target, column}, desired, false);
            cursor = window_.GetCursor();
        }
        size_t offset = (rows - 1) / 2;
        size_t new_top = (cursor.row_ >= offset) ? cursor.row_ - offset : 0;
        window_.SetViewportTop(buffer_, new_top);
        return;
    }
    case ScrollKind::ZBottom: {
        if (command.has_count_) {
            size_t target = command.count_ == 0 ? 0 : std::min(command.count_ - 1, last);
            size_t desired = window_.GetDesiredColumn();
            size_t column = window_.ColumnFromDesired(buffer_, target);
            window_.SetCursorAndDesired(buffer_, Position{target, column}, desired, false);
            cursor = window_.GetCursor();
        }
        size_t offset = rows - 1;
        size_t new_top = (cursor.row_ >= offset) ? cursor.row_ - offset : 0;
        window_.SetViewportTop(buffer_, new_top);
        return;
    }
    case ScrollKind::CtrlE: {
        size_t remaining = last - top;
        size_t new_top = (count >= remaining) ? last : top + count;
        protect_cursor(new_top);
        return;
    }
    case ScrollKind::CtrlY: {
        size_t new_top = (count >= top) ? 0 : top - count;
        protect_cursor(new_top);
        return;
    }
    case ScrollKind::CtrlD: {
        size_t shift = command.has_count_ ? count : std::max<size_t>(1, rows / 2);
        if (shift > rows) {
            shift = rows;
        }
        size_t max_top = (rows <= last + 1) ? (last + 1 - rows) : 0;
        size_t remaining_top = last - top;
        size_t target_top = (shift >= remaining_top) ? last : top + shift;
        size_t clamped_top = std::min(target_top, max_top);
        size_t new_top = std::max(top, clamped_top);
        size_t remaining_row = last - cursor.row_;
        size_t new_row = (shift >= remaining_row) ? last : cursor.row_ + shift;
        window_.SetViewportTop(buffer_, new_top);
        size_t desired = window_.GetDesiredColumn();
        size_t column = window_.ColumnFromDesired(buffer_, new_row);
        window_.SetCursorAndDesired(buffer_, Position{new_row, column}, desired, false);
        return;
    }
    case ScrollKind::CtrlU: {
        size_t shift = command.has_count_ ? count : std::max<size_t>(1, rows / 2);
        if (shift > rows) {
            shift = rows;
        }
        size_t new_top = (shift >= top) ? 0 : top - shift;
        size_t new_row = (shift >= cursor.row_) ? 0 : cursor.row_ - shift;
        window_.SetViewportTop(buffer_, new_top);
        size_t desired = window_.GetDesiredColumn();
        size_t column = window_.ColumnFromDesired(buffer_, new_row);
        window_.SetCursorAndDesired(buffer_, Position{new_row, column}, desired, false);
        return;
    }
    }
}

void Editor::ExecuteVisualToggle(const Command& command) {
    if (mode_ == Mode::Normal) {
        bool linewise = (command.char_arg_ == 'V');
        size_t target_size = 1;
        Position start = window_.GetCursor();
        if (command.has_count_) {
            if (last_visual_.valid_) {
                linewise = last_visual_.linewise_;
            }
            size_t base = last_visual_.valid_ ? (last_visual_.size_ == 0 ? 1 : last_visual_.size_) : 1;
            size_t count = command.count_ == 0 ? 1 : command.count_;
            if (count > 1000000 / base) {
                target_size = 1000000;
            } else {
                target_size = base * count;
            }
        }
        Position active = command.has_count_
                              ? ComputeVisualEndpoint(buffer_, start, linewise, target_size,
                                                      window_.GetDesiredColumn())
                              : start;
        mode_ = linewise ? Mode::VisualLine : Mode::Visual;
        visual_anchor_ = start;
        normal_parser_.Reset();
        normal_parser_.SetVisual(true);
        SyncCursorContext();
        if (active.row_ != start.row_ || active.column_ != start.column_) {
            if (linewise && command.has_count_) {
                window_.SetCursorAndDesired(buffer_, active, window_.GetDesiredColumn(), true);
            } else {
                window_.SetCursor(buffer_, active, true);
            }
        }
        return;
    }
    bool currently_line = (mode_ == Mode::VisualLine);
    char requested = command.char_arg_;
    if (!currently_line && requested == 'v') {
        mode_ = Mode::Normal;
        normal_parser_.Reset();
        normal_parser_.SetVisual(false);
        SyncCursorContext();
        window_.SetCursorKeepColumn(buffer_, window_.GetCursor(), false);
    } else if (!currently_line && requested == 'V') {
        mode_ = Mode::VisualLine;
        normal_parser_.Reset();
        normal_parser_.SetVisual(true);
        SyncCursorContext();
    } else if (currently_line && requested == 'v') {
        mode_ = Mode::Visual;
        normal_parser_.Reset();
        normal_parser_.SetVisual(true);
        SyncCursorContext();
    } else if (currently_line && requested == 'V') {
        mode_ = Mode::Normal;
        normal_parser_.Reset();
        normal_parser_.SetVisual(false);
        SyncCursorContext();
        window_.SetCursorKeepColumn(buffer_, window_.GetCursor(), false);
        return;
    }
}

void Editor::ExecuteVisualOperator(const Command& command) {
    bool linewise = (mode_ == Mode::VisualLine);
    Position active = window_.GetCursor();
    char op = command.char_arg_;
    ApplyVisualSelectionOperator(op, linewise, visual_anchor_, active, command.reg_, false);
}

Editor::VisualSelection Editor::BuildVisualSelection(bool linewise, Position anchor, Position active) const {
    VisualSelection selection;
    selection.linewise_ = linewise;
    if (linewise) {
        size_t low = std::min(anchor.row_, active.row_);
        size_t high = std::max(anchor.row_, active.row_);
        selection.start_row_ = low;
        selection.end_row_ = high;
        selection.start_ = Position{low, 0};
        selection.end_exclusive_ = Position{high, 0};
        selection.char_count_ = high - low + 1;
        return selection;
    }
    Position first = anchor;
    Position last = active;
    if (PositionLess(last, first)) {
        std::swap(first, last);
    }
    selection.start_row_ = first.row_;
    selection.end_row_ = last.row_;
    selection.start_ = first;
    const auto& last_line = buffer_.GetLineAt(last.row_);
    if (last.column_ < last_line.size()) {
        selection.end_exclusive_ = Position{last.row_, last.column_ + 1};
    } else if (last.row_ + 1 < buffer_.GetLineCount()) {
        selection.end_exclusive_ = Position{last.row_ + 1, 0};
    } else {
        selection.end_exclusive_ = Position{last.row_, last_line.size()};
    }
    if (PositionLess(selection.start_, selection.end_exclusive_)) {
        selection.char_count_ = ExtractText(selection.start_, selection.end_exclusive_).size();
    } else {
        selection.char_count_ = 0;
    }
    return selection;
}

void Editor::ApplyVisualSelectionOperator(char op, bool linewise, Position anchor, Position active, int reg,
                                          bool replay) {
    (void)replay;
    VisualSelection selection = BuildVisualSelection(linewise, anchor, active);
    size_t visual_size = selection.linewise_ ? (selection.end_row_ - selection.start_row_ + 1) : selection.char_count_;
    UpdateLastVisual(linewise, visual_size);
    mode_ = Mode::Normal;
    normal_parser_.Reset();
    normal_parser_.SetVisual(false);
    SyncCursorContext();
    Position selection_cursor = selection.start_;
    if (linewise && active.row_ < anchor.row_) {
        selection_cursor = active;
    }

    if (op == 'y') {
        if (selection.linewise_) {
            std::vector<std::string> lines;
            for (size_t row = selection.start_row_; row <= selection.end_row_; ++row) {
                lines.push_back(buffer_.GetLineAt(row));
            }
            WriteRegister(reg, true, lines);
            window_.SetCursor(buffer_, selection_cursor, false);
        } else {
            if (PositionLess(selection.start_, selection.end_exclusive_)) {
                std::string text = ExtractText(selection.start_, selection.end_exclusive_);
                WriteTextRegister(reg, false, text);
            }
            window_.SetCursor(buffer_, selection_cursor, false);
        }
        mode_ = Mode::Normal;
        normal_parser_.Reset();
        normal_parser_.SetVisual(false);
        return;
    }

    if (op == 'd') {
        if (selection.linewise_) {
            EditRange range = BuildLineRange(selection.start_row_, selection.end_row_);
            Command command;
            command.reg_ = reg;
            UpdateLineSnapshot(selection.start_row_, 0);
            ApplyRangeDelete(range, selection.start_, command, {}, 1, false);
            UpdateRepeatVisual(true, visual_size, 'd', {});
        } else if (PositionLess(selection.start_, selection.end_exclusive_)) {
            EditRange range;
            range.ok_ = true;
            range.linewise_ = false;
            range.start_ = selection.start_;
            range.end_ = selection.end_exclusive_;
            Command command;
            command.reg_ = reg;
            UpdateLineSnapshot(selection.start_.row_, selection.start_.column_);
            ApplyRangeDelete(range, selection.start_, command, {}, 1, false);
            UpdateRepeatVisual(false, visual_size, 'd', {});
        }
        mode_ = Mode::Normal;
        normal_parser_.Reset();
        normal_parser_.SetVisual(false);
        return;
    }

    if (op == 'c') {
        std::vector<std::string> original_lines = buffer_.Lines();
        if (selection.linewise_) {
            size_t first = selection.start_row_;
            size_t last = selection.end_row_;
            size_t count = last - first + 1;
            std::vector<std::string> original;
            for (size_t row = first; row <= last; ++row) {
                original.push_back(buffer_.GetLineAt(row));
            }
            WriteRegister(reg, true, original);
            UpdateLineSnapshot(first, 0);
            AdjustMarksDeleteLines(first, count);
            auto& lines = buffer_.Lines();
            lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(first),
                        lines.begin() + static_cast<std::ptrdiff_t>(last + 1));
            lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(first), std::string());
            AdjustMarksInsertLines(first, 1);
            EnterInsert(Position{first, 0}, true, true, Position{first, 0}, {}, 1, false, 1, true, true, visual_size, 'c',
                        std::move(original_lines));
        } else {
            bool nonempty = PositionLess(selection.start_, selection.end_exclusive_);
            if (nonempty) {
                std::string text = ExtractText(selection.start_, selection.end_exclusive_);
                WriteTextRegister(reg, false, text);
                UpdateLineSnapshot(selection.start_.row_, selection.start_.column_);
                AdjustMarksCharDeleteRange(selection.start_, selection.end_exclusive_);
                DeleteCharRange(selection.start_, selection.end_exclusive_);
            }
            EnterInsert(selection.start_, true, nonempty, selection.start_, {}, 1, false, 1, true, false, visual_size, 'c',
                        std::move(original_lines));
        }
        return;
    }

    if (op == '>' || op == '<') {
        size_t first_row;
        size_t last_row;
        if (selection.linewise_) {
            first_row = selection.start_row_;
            last_row = selection.end_row_;
        } else {
            if (!PositionLess(selection.start_, selection.end_exclusive_)) {
                mode_ = Mode::Normal;
                normal_parser_.Reset();
                normal_parser_.SetVisual(false);
                return;
            }
            first_row = selection.start_.row_;
            if (selection.end_exclusive_.column_ == 0) {
                last_row = (selection.end_exclusive_.row_ == 0) ? first_row : selection.end_exclusive_.row_ - 1;
            } else {
                last_row = selection.end_exclusive_.row_;
            }
            if (last_row < first_row) {
                last_row = first_row;
            }
        }
        size_t total = buffer_.GetLineCount();
        if (last_row >= total) {
            last_row = total - 1;
        }
        if (first_row >= total) {
            first_row = total - 1;
        }
        bool right = (op == '>');
        const auto& lines = buffer_.Lines();
        std::vector<std::pair<size_t, std::string>> changed_lines;
        for (size_t row = first_row; row <= last_row; ++row) {
            const auto& line = lines[row];
            if (line.empty()) {
                continue;
            }
            size_t leading = 0;
            while (leading < line.size() && (line[leading] == ' ' || line[leading] == '\t')) {
                ++leading;
            }
            size_t width = LeadingWhitespaceWidth(line, leading);
            std::string content = line.substr(leading);
            std::string replacement;
            if (right) {
                replacement = std::string(width + 4, ' ');
            } else {
                replacement = std::string(width >= 4 ? width - 4 : 0, ' ');
            }
            replacement += content;
            if (replacement != line) {
                changed_lines.push_back({row, std::move(replacement)});
            }
        }
        if (!changed_lines.empty()) {
            UpdateLineSnapshot(first_row, selection.start_.column_);
            auto& mutable_lines = buffer_.Lines();
            for (const auto& entry : changed_lines) {
                mutable_lines[entry.first] = entry.second;
            }
            CommitEdit(selection.start_, TrailingStyle::Normal);
            UpdateRepeatVisual(linewise, visual_size, op, {});
        }
        const auto& first_line = buffer_.GetLineAt(first_row);
        window_.SetCursor(buffer_, Position{first_row, FirstNonSpaceOnlyIndex(first_line)}, false);
        mode_ = Mode::Normal;
        normal_parser_.Reset();
        normal_parser_.SetVisual(false);
        return;
    }

    if (op == '~') {
        struct ToggleRange {
            size_t row;
            size_t begin;
            size_t end;
        };
        std::vector<ToggleRange> ranges;
        if (selection.linewise_) {
            for (size_t row = selection.start_row_; row <= selection.end_row_; ++row) {
                size_t length = buffer_.GetLineAt(row).size();
                if (length > 0) {
                    ranges.push_back({row, 0, length});
                }
            }
        } else if (PositionLess(selection.start_, selection.end_exclusive_)) {
            size_t first_row = selection.start_.row_;
            size_t last_row;
            size_t last_limit = 0;
            if (selection.end_exclusive_.column_ > 0) {
                last_row = selection.end_exclusive_.row_;
                last_limit = selection.end_exclusive_.column_;
            } else {
                last_row = selection.end_exclusive_.row_ == 0 ? first_row : selection.end_exclusive_.row_ - 1;
                last_limit = buffer_.GetLineAt(last_row).size();
            }
            for (size_t row = first_row; row <= last_row; ++row) {
                const auto& line = buffer_.GetLineAt(row);
                if (line.empty()) {
                    continue;
                }
                size_t start_col = (row == first_row) ? selection.start_.column_ : 0;
                size_t end_col = (row == last_row) ? last_limit : line.size();
                start_col = std::min(start_col, line.size());
                end_col = std::min(end_col, line.size());
                if (start_col < end_col) {
                    ranges.push_back({row, start_col, end_col});
                }
            }
        }
        bool any_letter = false;
        for (const auto& range : ranges) {
            const auto& line = buffer_.GetLineAt(range.row);
            for (size_t c = range.begin; c < range.end; ++c) {
                if (IsAsciiLetter(line[c])) {
                    any_letter = true;
                    break;
                }
            }
            if (any_letter) {
                break;
            }
        }
        if (any_letter) {
            size_t first_row = ranges.empty() ? selection.start_.row_ : ranges.front().row;
            UpdateLineSnapshot(first_row, selection.start_.column_);
            auto& lines = buffer_.Lines();
            for (const auto& range : ranges) {
                auto& line = lines[range.row];
                for (size_t c = range.begin; c < range.end; ++c) {
                    char ch = line[c];
                    if (ch >= 'a' && ch <= 'z') {
                        line[c] = static_cast<char>(ch - 'a' + 'A');
                    } else if (ch >= 'A' && ch <= 'Z') {
                        line[c] = static_cast<char>(ch - 'A' + 'a');
                    }
                }
            }
            CommitEdit(selection.start_, TrailingStyle::Normal);
            UpdateRepeatVisual(linewise, visual_size, '~', {});
        }
        window_.SetCursor(buffer_, selection_cursor, false);
        mode_ = Mode::Normal;
        normal_parser_.Reset();
        normal_parser_.SetVisual(false);
        return;
    }

    mode_ = Mode::Normal;
    normal_parser_.Reset();
    normal_parser_.SetVisual(false);
}

void Editor::ExecuteVisualTextObject(const Command& command) {
    Position active = window_.GetCursor();
    Position anchor = visual_anchor_;
    TextObjType object = command.motion_.object_;
    bool quote_object = object == TextObjType::DoubleQuote || object == TextObjType::SingleQuote ||
                        object == TextObjType::Backtick;

    auto outcome_endpoints = [&](const MotionOutcome& result, Position& out_start, Position& out_last) -> bool {
        if (!result.ok_ || result.linewise_ || result.visual_positions_) {
            return false;
        }
        out_start = result.char_start_;
        Position end = result.char_end_;
        if (!PositionLess(out_start, end)) {
            out_last = out_start;
            return true;
        }
        if (object == TextObjType::Word || object == TextObjType::WORD) {
            if (end.column_ > 0) {
                out_last = Position{end.row_, end.column_ - 1};
            } else {
                out_last = end;
            }
        } else if (object == TextObjType::Sentence) {
            if (end.column_ > 0) {
                out_last = Position{end.row_, end.column_ - 1};
            } else if (end.row_ > 0) {
                size_t previous_row = end.row_ - 1;
                size_t previous_length = buffer_.GetLineAt(previous_row).size();
                out_last = Position{previous_row, previous_length > 0 ? previous_length - 1 : 0};
            } else {
                out_last = Position{0, 0};
            }
        } else if (end.column_ > 0) {
            out_last = Position{end.row_, end.column_ - 1};
        } else if (end.row_ > 0) {
            size_t previous_row = end.row_ - 1;
            out_last = Position{previous_row, buffer_.GetLineAt(previous_row).size()};
        } else {
            out_last = Position{0, 0};
        }
        return true;
    };

    auto apply_single = [&](const MotionOutcome& result) {
        if (result.linewise_) {
            size_t first = result.line_start_;
            size_t last = result.line_end_;
            visual_anchor_ = Position{first, 0};
            mode_ = Mode::VisualLine;
            visual_line_object_active_ = true;
            normal_parser_.Reset();
            normal_parser_.SetVisual(true);
            window_.SetCursor(buffer_, Position{last, 0}, false);
            return;
        }
        visual_line_object_active_ = false;
        if (result.visual_positions_) {
            visual_anchor_ = result.visual_anchor_;
            mode_ = Mode::Visual;
            normal_parser_.Reset();
            normal_parser_.SetVisual(true);
            window_.SetCursor(buffer_, result.visual_active_, true);
            return;
        }
        Position start = result.char_start_;
        Position end = result.char_end_;
        if (!PositionLess(start, end)) {
            mode_ = Mode::Visual;
            visual_anchor_ = start;
            normal_parser_.Reset();
            normal_parser_.SetVisual(true);
            window_.SetCursor(buffer_, start, true);
            return;
        }
        Position last_active{};
        outcome_endpoints(result, start, last_active);
        visual_anchor_ = start;
        mode_ = Mode::Visual;
        normal_parser_.Reset();
        normal_parser_.SetVisual(true);
        window_.SetCursor(buffer_, last_active, true);
    };

    bool same_position = PositionEqual(active, anchor);
    if (quote_object && !same_position) {
        MotionOutcome result = ResolveTextObject(buffer_, anchor, command.motion_, command.count_);
        if (!result.ok_) {
            return;
        }
        apply_single(result);
        return;
    }

    if (object == TextObjType::Paragraph && visual_line_object_active_) {
        size_t first = std::min(anchor.row_, active.row_);
        size_t last = std::max(anchor.row_, active.row_);
        size_t steps = command.count_ == 0 ? 1 : command.count_;
        bool any = false;
        for (size_t step = 0; step < steps; ++step) {
            if (last + 1 >= buffer_.GetLineCount()) {
                break;
            }
            MotionOutcome result =
                ResolveTextObject(buffer_, Position{last + 1, 0}, command.motion_, 1);
            if (!result.ok_ || !result.linewise_) {
                break;
            }
            any = true;
            first = std::min(first, result.line_start_);
            last = std::max(last, result.line_end_);
        }
        if (!any) {
            return;
        }
        visual_anchor_ = Position{first, 0};
        mode_ = Mode::VisualLine;
        normal_parser_.Reset();
        normal_parser_.SetVisual(true);
        window_.SetCursor(buffer_, Position{last, 0}, false);
        return;
    }

    bool word_object = object == TextObjType::Word || object == TextObjType::WORD;
    bool bracket_object = object == TextObjType::Paren || object == TextObjType::Bracket ||
                          object == TextObjType::Brace || object == TextObjType::Angle;
    if (bracket_object) {
        MotionOutcome result = ResolveVisualBracketObject(buffer_, anchor, active, command.motion_, command.count_);
        if (result.ok_) {
            apply_single(result);
        }
        return;
    }
    if (same_position && !word_object) {
        MotionOutcome result = ResolveTextObject(buffer_, active, command.motion_, command.count_);
        if (!result.ok_) {
            return;
        }
        apply_single(result);
        return;
    }

    if (word_object) {
        MotionOutcome result = ResolveVisualWordObject(buffer_, anchor, active, command.motion_, command.count_);
        if (result.ok_) {
            apply_single(result);
        }
        return;
    }

    if (object == TextObjType::Sentence) {
        bool forward = PositionLess(anchor, active);
        bool any = false;
        Position cursor = active;
        Position union_min = forward ? anchor : active;
        Position union_max = forward ? active : anchor;
        size_t steps = command.count_ == 0 ? 1 : command.count_;
        auto previous_char = [&](Position position, Position& out) -> bool {
            size_t row_length = buffer_.GetLineAt(position.row_).size();
            size_t column = std::min(position.column_, row_length);
            if (column > 0) {
                out = Position{position.row_, column - 1};
                return true;
            }
            if (position.row_ > 0) {
                size_t previous_row = position.row_ - 1;
                size_t previous_length = buffer_.GetLineAt(previous_row).size();
                if (previous_length > 0) {
                    out = Position{previous_row, previous_length - 1};
                    return true;
                }
                Position scan{previous_row, 0};
                while (true) {
                    if (scan.row_ == 0) {
                        return false;
                    }
                    --scan.row_;
                    size_t length = buffer_.GetLineAt(scan.row_).size();
                    if (length > 0) {
                        out = Position{scan.row_, length - 1};
                        return true;
                    }
                }
            }
            return false;
        };
        auto next_char = [&](Position position, Position& out) -> bool {
            const auto& line = buffer_.GetLineAt(position.row_);
            if (position.column_ + 1 < line.size()) {
                out = Position{position.row_, position.column_ + 1};
                return true;
            }
            if (position.row_ + 1 < buffer_.GetLineCount()) {
                out = Position{position.row_ + 1, 0};
                return true;
            }
            return false;
        };
        for (size_t step = 0; step < steps; ++step) {
            Position probe{};
            if (forward) {
                if (!next_char(cursor, probe)) {
                    break;
                }
            } else if (!previous_char(cursor, probe)) {
                break;
            }
            MotionOutcome part = ResolveTextObject(buffer_, probe, command.motion_, 1, false);
            Position part_start{};
            Position part_last{};
            if (!outcome_endpoints(part, part_start, part_last)) {
                break;
            }
            any = true;
            Position part_min = PositionLess(part_last, part_start) ? part_last : part_start;
            Position part_max = PositionLess(part_last, part_start) ? part_start : part_last;
            if (!forward && PositionLess(part_min, union_min)) {
                union_min = part_min;
            }
            if (forward && PositionLess(union_max, part_max)) {
                union_max = part_max;
            }
            cursor = forward ? part_max : part_min;
        }
        if (!any) {
            return;
        }
        visual_anchor_ = forward ? union_min : union_max;
        mode_ = Mode::Visual;
        visual_line_object_active_ = false;
        normal_parser_.Reset();
        normal_parser_.SetVisual(true);
        window_.SetCursor(buffer_, forward ? union_max : union_min, true);
        return;
    }

    MotionOutcome outcome = ResolveTextObject(buffer_, active, command.motion_, command.count_);
    if (!outcome.ok_) {
        return;
    }
    apply_single(outcome);
}

void Editor::ExecuteSearchStart(const Command& command) {
    bool from_visual = (mode_ == Mode::Visual || mode_ == Mode::VisualLine);
    search_visual_ = from_visual;
    search_visual_line_ = (mode_ == Mode::VisualLine);
    mode_ = Mode::Search;
    search_input_.clear();
    search_leader_ = command.char_arg_;
    search_count_ = command.count_;
    pending_search_operator_ = false;
    pending_search_command_ = Command{};
    message_.clear();
    normal_parser_.Reset();
    normal_parser_.SetVisual(false);
}

void Editor::ExecuteMarkSet(const Command& command) {
    int index = command.mark_ - 'a';
    if (index < 0 || index >= 26) {
        return;
    }
    marks_[static_cast<size_t>(index)] = window_.GetCursor();
    mark_snapshots_[buffer_.GetCurrentId()] = marks_;
}

void Editor::ExecuteMacroRecord(const Command& command) {
    recording_ = true;
    recording_register_ = command.mark_reg_;
    recording_keys_.clear();
}

void Editor::ExecuteMacroPlay(const Command& command) {
    int reg = (command.char_arg_ == 'Q') ? last_macro_register_ : command.mark_reg_;
    if (reg < 0 || reg >= 26) {
        return;
    }
    const Register& source = registers_[static_cast<size_t>(reg)];
    std::vector<KeyEvent> keys;
    if (source.kind_ == Register::Kind::Macro) {
        keys = source.keys_;
    } else if (source.kind_ == Register::Kind::Text) {
        std::string text = JoinLinesWithNewline(source.lines_);
        if (source.linewise_ && !text.empty()) {
            text.push_back('\n');
        }
        for (char ch : text) {
            if (ch == '\n') {
                keys.push_back(KeyEvent{KeyCode::Enter, 0});
            } else {
                keys.push_back(KeyEvent::Character(ch));
            }
        }
    }
    if (keys.empty()) {
        return;
    }
    size_t count = command.count_ == 0 ? 1 : command.count_;
    PlaybackKeys(keys, count);
}

void Editor::PlaybackKeys(const std::vector<KeyEvent>& keys, size_t repeat) {
    if (keys.empty() || repeat == 0) {
        return;
    }
    bool outer = (macro_depth_ == 0);
    ++macro_depth_;
    if (outer) {
        macro_playback_active_ = true;
        group_active_ = false;
        group_has_edit_ = false;
    }
    for (size_t repetition = 0; repetition < repeat && running_; ++repetition) {
        for (const auto& key : keys) {
            if (!running_) {
                break;
            }
            ProcessKey(key, false);
        }
    }
    --macro_depth_;
    if (outer) {
        FlushGroup();
        macro_playback_active_ = false;
    }
}

void Editor::StopRecording() {
    if (recording_register_ < 0 || recording_register_ >= 26) {
        recording_ = false;
        recording_keys_.clear();
        return;
    }
    Register reg;
    reg.kind_ = Register::Kind::Macro;
    reg.linewise_ = false;
    reg.lines_.clear();
    reg.keys_ = recording_keys_;
    registers_[static_cast<size_t>(recording_register_)] = reg;
    last_macro_register_ = recording_register_;
    recording_ = false;
    recording_register_ = -1;
    recording_keys_.clear();
}

void Editor::UpdateRepeatNormal(const std::vector<KeyEvent>& keys, size_t count, bool has_count) {
    repeat_ = RepeatRecord{};
    repeat_.valid_ = true;
    repeat_.is_visual_ = false;
    repeat_.keys_ = keys;
    repeat_.count_ = count == 0 ? 1 : count;
    repeat_.has_count_ = has_count;
}

void Editor::UpdateRepeatVisual(bool linewise, size_t size, char op, const std::vector<KeyEvent>& insert_keys) {
    repeat_ = RepeatRecord{};
    repeat_.valid_ = true;
    repeat_.is_visual_ = true;
    repeat_.visual_line_ = linewise;
    repeat_.visual_size_ = size;
    repeat_.visual_op_ = op;
    repeat_.visual_insert_keys_ = insert_keys;
}

void Editor::UpdateLastVisual(bool linewise, size_t size) {
    last_visual_.valid_ = true;
    last_visual_.linewise_ = linewise;
    last_visual_.size_ = size;
}

void Editor::SetupVisualFromCursor(bool linewise, size_t size) {
    Position start = window_.GetCursor();
    Position active = ComputeVisualEndpoint(buffer_, start, linewise, size, window_.GetDesiredColumn());
    mode_ = linewise ? Mode::VisualLine : Mode::Visual;
    visual_anchor_ = start;
    normal_parser_.Reset();
    normal_parser_.SetVisual(true);
    SyncCursorContext();
    window_.SetCursor(buffer_, active, false);
}

void Editor::HandleVisual(KeyEvent key) {
    message_.clear();
    Command command = normal_parser_.Feed(key);
    ExecuteCommand(command);
}

void Editor::HandleCommandLine(KeyEvent key) {
    if (key.code_ == KeyCode::Escape) {
        LeaveCommandLine();
        return;
    }
    if (key.code_ == KeyCode::Enter) {
        ExecuteCommandLine();
        return;
    }
    if (key.code_ == KeyCode::Backspace || key.code_ == KeyCode::Delete) {
        if (!command_.empty()) {
            command_.pop_back();
        }
        return;
    }
    if (key.code_ == KeyCode::Character) {
        char value = key.value_;
        if (IsPrintableChar(value)) {
            command_.push_back(value);
        }
    }
}

void Editor::LeaveCommandLine() {
    mode_ = Mode::Normal;
    command_.clear();
    normal_parser_.Reset();
    normal_parser_.SetVisual(false);
}

void Editor::ExecuteCommandLine() {
    std::string cmd = Trim(command_);
    LeaveCommandLine();
    if (cmd.empty()) {
        return;
    }
    size_t separator = cmd.find_first_of(" \t");
    std::string name;
    std::string argument;
    if (separator == std::string::npos) {
        name = cmd;
    } else {
        name = cmd.substr(0, separator);
        argument = Trim(cmd.substr(separator + 1));
    }
    bool force = false;
    std::string base = name;
    if (!base.empty() && base.back() == '!') {
        force = true;
        base.pop_back();
    }
    auto is_one_of = [](const std::string& value, std::initializer_list<const char*> options) {
        for (const char* option : options) {
            if (value == option) {
                return true;
            }
        }
        return false;
    };
    bool edit_command = is_one_of(base, {"e", "ed", "edi", "edit"});
    bool quoted = argument.size() >= 2 &&
                  ((argument.front() == '"' && argument.back() == '"') ||
                   (argument.front() == '\'' && argument.back() == '\''));
    if (quoted) {
        argument = argument.substr(1, argument.size() - 2);
    } else if (argument.find_first_of(" \t") != std::string::npos) {
        message_ = "E172: Only one file name allowed";
        return;
    }
    if (base == "wq") {
        if (HandleWriteCommand(argument)) {
            running_ = false;
        }
        return;
    }
    if (is_one_of(base, {"w", "wr", "wri", "writ", "write"})) {
        HandleWriteCommand(argument);
        return;
    }
    if (is_one_of(base, {"q", "qu", "qui", "quit"})) {
        if (!argument.empty()) {
            message_ = "E488: Trailing characters: " + argument;
            return;
        }
        if (!force && buffer_.IsModified()) {
            message_ = "E37: No write since last change (add ! to override)";
            return;
        }
        running_ = false;
        return;
    }
    if (edit_command) {
        HandleEditCommand(argument, force);
        return;
    }
    if (base == "set" && !force) {
        HandleSetCommand(argument);
        return;
    }
    message_ = "E492: Not an editor command: " + cmd;
}

bool Editor::HandleWriteCommand(const std::string& argument) {
    std::filesystem::path target;
    bool has_argument = !argument.empty();
    if (!has_argument) {
        if (buffer_.GetPath().empty()) {
            message_ = "E32: No file name";
            return false;
        }
        target = buffer_.GetPath();
    } else {
        target = std::filesystem::path(argument);
    }
    try {
        buffer_.WriteToPath(target);
    } catch (const std::exception& error) {
        message_ = error.what();
        return false;
    }
    if (buffer_.GetPath().empty()) {
        buffer_.SetPath(target);
        buffer_.MarkSavedCurrent();
    } else if (SameFilePath(buffer_.GetPath(), target)) {
        buffer_.MarkSavedCurrent();
    }
    std::string filename = has_argument ? target.filename().string() : buffer_.GetDisplayName();
    if (filename.empty()) {
        filename = target.string();
    }
    message_ = "\"" + filename + "\" " + std::to_string(buffer_.GetLineCount()) + "L";
    return true;
}

bool Editor::HandleEditCommand(const std::string& argument, bool force) {
    std::filesystem::path target;
    if (argument.empty()) {
        if (buffer_.GetPath().empty()) {
            message_ = "E32: No file name";
            return false;
        }
        target = buffer_.GetPath();
    } else {
        target = std::filesystem::path(argument);
    }
    if (!force && buffer_.IsModified()) {
        message_ = "E37: No write since last change (add ! to override)";
        return false;
    }
    try {
        buffer_.LoadFile(target);
    } catch (const std::exception& error) {
        message_ = error.what();
        return false;
    }
    line_snapshot_ = LineSnapshot{};
    marks_.fill(std::nullopt);
    mark_snapshots_.clear();
    mark_snapshots_[0] = marks_;
    normal_parser_.Reset();
    normal_parser_.SetVisual(false);
    mode_ = Mode::Normal;
    SyncCursorContext();
    window_.InvalidateVirtualColumn();
    window_.ResetViewport();
    window_.SetCursor(buffer_, Position{0, 0}, false);
    search_input_.clear();
    pending_search_operator_ = false;
    pending_search_command_ = Command{};
    std::string filename = target.filename().string();
    if (filename.empty()) {
        filename = target.string();
    }
    message_ = "\"" + filename + "\" " + std::to_string(buffer_.GetLineCount()) + "L";
    return true;
}

void Editor::HandleSetCommand(const std::string& argument) {
    if (argument == "nu" || argument == "number") {
        show_number_ = true;
    } else if (argument == "nonu" || argument == "nonumber") {
        show_number_ = false;
    } else if (argument == "rnu" || argument == "relativenumber") {
        show_relativenumber_ = true;
    } else if (argument == "nornu" || argument == "norelativenumber") {
        show_relativenumber_ = false;
    } else {
        message_ = "E518: Unknown option: " + argument;
        return;
    }
    if (window_.GetDesiredColumn() != static_cast<size_t>(-1)) {
        window_.InvalidateVirtualColumn();
        window_.SetDesiredColumn(window_.CursorVirtualColumn(buffer_));
    }
}

void Editor::HandleSearch(KeyEvent key) {
    if (key.code_ == KeyCode::Escape) {
        bool visual = search_visual_;
        bool visual_line = search_visual_line_;
        search_visual_ = false;
        search_visual_line_ = false;
        search_input_.clear();
        pending_search_operator_ = false;
        pending_search_command_ = Command{};
        normal_parser_.Reset();
        if (visual) {
            mode_ = visual_line ? Mode::VisualLine : Mode::Visual;
            normal_parser_.SetVisual(true);
        } else {
            mode_ = Mode::Normal;
            normal_parser_.SetVisual(false);
        }
        return;
    }
    if (key.code_ == KeyCode::Enter) {
        FinalizeSearch();
        return;
    }
    if (key.code_ == KeyCode::Backspace) {
        if (!search_input_.empty()) {
            search_input_.pop_back();
        }
        return;
    }
    if (key.code_ == KeyCode::Character) {
        char value = key.value_;
        if (IsPrintableChar(value)) {
            search_input_.push_back(value);
        }
    }
}

void Editor::FinalizeSearch() {
    bool visual = search_visual_;
    bool visual_line = search_visual_line_;
    bool forward = (search_leader_ == '/');
    std::string input = search_input_;
    if (!input.empty()) {
        search_.pattern = input;
    }
    if (search_.pattern.empty()) {
        search_visual_ = false;
        search_visual_line_ = false;
        search_input_.clear();
        pending_search_operator_ = false;
        pending_search_command_ = Command{};
        normal_parser_.Reset();
        if (visual) {
            mode_ = visual_line ? Mode::VisualLine : Mode::Visual;
            normal_parser_.SetVisual(true);
        } else {
            mode_ = Mode::Normal;
            normal_parser_.SetVisual(false);
        }
        return;
    }
    search_.forward_ = forward;

    std::string pattern = search_.pattern;
    size_t count = search_count_ == 0 ? 1 : search_count_;
    bool had_operator = pending_search_operator_;
    Command operator_command = pending_search_command_;
    Position origin = window_.GetCursor();

    search_visual_ = false;
    search_visual_line_ = false;
    search_input_.clear();
    pending_search_operator_ = false;
    pending_search_command_ = Command{};
    normal_parser_.Reset();
    normal_parser_.SetVisual(false);

    auto found = FindNextSearch(buffer_, pattern, origin, forward, count);
    if (!found.has_value()) {
        if (visual) {
            mode_ = visual_line ? Mode::VisualLine : Mode::Visual;
            normal_parser_.SetVisual(true);
        } else {
            mode_ = Mode::Normal;
            normal_parser_.SetVisual(false);
        }
        return;
    }
    Position target = *found;
    if (!had_operator) {
        if (visual) {
            mode_ = visual_line ? Mode::VisualLine : Mode::Visual;
            normal_parser_.SetVisual(true);
        } else {
            mode_ = Mode::Normal;
            normal_parser_.SetVisual(false);
        }
        window_.SetCursor(buffer_, target, false);
        return;
    }
    mode_ = Mode::Normal;
    for (char ch : input) {
        operator_command.keys_.push_back(KeyEvent::Character(ch));
    }
    operator_command.keys_.push_back(KeyEvent{KeyCode::Enter, 0});
    EditRange range;
    range.ok_ = true;
    range.linewise_ = false;
    Position low = origin;
    Position high = target;
    if (PositionLess(high, low)) {
        std::swap(low, high);
    }
    range.start_ = low;
    range.end_ = high;
    if (operator_command.op_ == Operator::Delete) {
        ConvertDeleteRangeAutoLinewise(range);
    }
    if (operator_command.op_ == Operator::Yank) {
        if (PositionLess(range.start_, range.end_)) {
            std::string text = ExtractText(range.start_, range.end_);
            WriteTextRegister(operator_command.reg_, false, text);
            window_.SetCursor(buffer_, range.start_, false);
        }
        return;
    }
    if (operator_command.op_ == Operator::IndentRight || operator_command.op_ == Operator::IndentLeft) {
        ApplyShift(range, operator_command.op_ == Operator::IndentRight, operator_command);
        return;
    }
    ExecuteOperatorRange(operator_command, range);
}

std::string Editor::ExtractText(Position start, Position end) const {
    if (!PositionLess(start, end)) {
        return std::string();
    }
    const auto& lines = buffer_.Lines();
    if (start.row_ == end.row_) {
        const auto& line = lines[start.row_];
        size_t begin = std::min(start.column_, line.size());
        size_t finish = std::min(end.column_, line.size());
        if (finish <= begin) {
            return std::string();
        }
        return line.substr(begin, finish - begin);
    }
    std::string result;
    const auto& first_line = lines[start.row_];
    size_t begin = std::min(start.column_, first_line.size());
    result += first_line.substr(begin);
    for (size_t row = start.row_ + 1; row < end.row_ && row < lines.size(); ++row) {
        result.push_back('\n');
        result += lines[row];
    }
    result.push_back('\n');
    if (end.row_ < lines.size()) {
        const auto& last_line = lines[end.row_];
        size_t finish = std::min(end.column_, last_line.size());
        result += last_line.substr(0, finish);
    }
    return result;
}

std::vector<std::string> Editor::SplitTextLines(const std::string& text) const {
    return SplitTextByNewline(text);
}

void Editor::DeleteCharRange(Position start, Position end) {
    if (!PositionLess(start, end)) {
        return;
    }
    auto& lines = buffer_.Lines();
    if (start.row_ == end.row_) {
        if (start.row_ >= lines.size()) {
            return;
        }
        auto& line = lines[start.row_];
        size_t begin = std::min(start.column_, line.size());
        size_t finish = std::min(end.column_, line.size());
        if (finish > begin) {
            line.erase(begin, finish - begin);
        }
        return;
    }
    size_t first_row = start.row_;
    size_t last_row = end.row_;
    if (first_row >= lines.size()) {
        return;
    }
    if (last_row >= lines.size()) {
        last_row = lines.size() - 1;
    }
    if (last_row < first_row) {
        return;
    }
    const auto& first_line = lines[first_row];
    std::string prefix = start.column_ <= first_line.size() ? first_line.substr(0, start.column_) : first_line;
    std::string suffix;
    if (last_row < lines.size()) {
        const auto& last_line = lines[last_row];
        suffix = end.column_ <= last_line.size() ? last_line.substr(end.column_) : std::string();
    }
    lines[first_row] = prefix + suffix;
    lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(first_row) + 1,
                lines.begin() + static_cast<std::ptrdiff_t>(last_row) + 1);
}

void Editor::WriteRegister(int reg, bool linewise, const std::vector<std::string>& lines) {
    Register value;
    value.kind_ = Register::Kind::Text;
    value.linewise_ = linewise;
    value.lines_ = lines;
    value.keys_.clear();
    unnamed_ = value;
    if (reg >= 0 && reg < 26) {
        registers_[static_cast<size_t>(reg)] = value;
    }
}

void Editor::WriteTextRegister(int reg, bool linewise, const std::string& text) {
    WriteRegister(reg, linewise, SplitTextLines(text));
}

const Editor::Register* Editor::ReadRegister(int reg) const {
    if (reg >= 0 && reg < 26) {
        return &registers_[static_cast<size_t>(reg)];
    }
    return &unnamed_;
}

bool Editor::RegisterHasContent(const Register& reg) const {
    return reg.kind_ != Register::Kind::Empty;
}

std::string Editor::MacroRegisterText(const std::vector<KeyEvent>& keys) const {
    std::string text;
    for (const auto& key : keys) {
        switch (key.code_) {
            case KeyCode::Character:
                text.push_back(key.value_);
                break;
            case KeyCode::Escape:
                text.push_back('\x1b');
                break;
            case KeyCode::Enter:
                text.push_back('\r');
                break;
            case KeyCode::Backspace:
                text.push_back('\b');
                break;
            case KeyCode::Delete:
                text.push_back('\x7f');
                break;
            case KeyCode::ArrowLeft:
                text += "\x1b[D";
                break;
            case KeyCode::ArrowRight:
                text += "\x1b[C";
                break;
            case KeyCode::ArrowUp:
                text += "\x1b[A";
                break;
            case KeyCode::ArrowDown:
                text += "\x1b[B";
                break;
            case KeyCode::Home:
                text += "\x1b[H";
                break;
            case KeyCode::End:
                text += "\x1b[F";
                break;
            case KeyCode::PageUp:
                text += "\x1b[5~";
                break;
            case KeyCode::PageDown:
                text += "\x1b[6~";
                break;
        }
    }
    return text;
}

void Editor::CommitEdit(Position restore, TrailingStyle style) {
    if (macro_playback_active_) {
        if (!group_active_) {
            group_active_ = true;
            group_has_edit_ = false;
        }
        if (!group_has_edit_) {
            group_has_edit_ = true;
            group_restore_ = restore;
            group_style_ = style;
        }
        buffer_.MarkDirty();
        buffer_.TouchVersion();
        return;
    }
    buffer_.PushEdit(restore, style);
    RecordMarksSnapshot();
}

void Editor::FlushGroup() {
    if (group_active_ && group_has_edit_) {
        buffer_.PushEdit(group_restore_, group_style_);
        RecordMarksSnapshot();
    }
    group_active_ = false;
    group_has_edit_ = false;
}

void Editor::UpdateLineSnapshot(size_t row, std::optional<size_t> column) {
    if (row >= buffer_.GetLineCount()) {
        return;
    }
    if (!line_snapshot_.valid_ || line_snapshot_.row_ != row) {
        line_snapshot_.valid_ = true;
        line_snapshot_.row_ = row;
        line_snapshot_.content_ = buffer_.GetLineAt(row);
        if (column.has_value()) {
            line_snapshot_.column_ = *column;
        } else {
            Position cursor = window_.GetCursor();
            line_snapshot_.column_ = (cursor.row_ == row) ? cursor.column_ : 0;
        }
    }
}

void Editor::UpdateLineSnapshotCustom(size_t row, const std::string& content, size_t column) {
    if (!line_snapshot_.valid_ || line_snapshot_.row_ != row) {
        line_snapshot_.valid_ = true;
        line_snapshot_.row_ = row;
        line_snapshot_.content_ = content;
        line_snapshot_.column_ = column;
    }
}

void Editor::RecordMarksSnapshot() {
    mark_snapshots_[buffer_.GetCurrentId()] = marks_;
}

void Editor::RestoreMarksForCurrent() {
    auto iterator = mark_snapshots_.find(buffer_.GetCurrentId());
    if (iterator != mark_snapshots_.end()) {
        marks_ = iterator->second;
    } else {
        marks_.fill(std::nullopt);
    }
}

void Editor::AdjustMarksInsertLines(size_t at_row, size_t count) {
    if (count == 0) {
        return;
    }
    for (auto& mark : marks_) {
        if (mark.has_value() && mark->row_ >= at_row) {
            mark->row_ += count;
        }
    }
}

void Editor::AdjustMarksDeleteLines(size_t start_row, size_t count) {
    if (count == 0) {
        return;
    }
    size_t end_row = start_row + count;
    for (auto& mark : marks_) {
        if (!mark.has_value()) {
            continue;
        }
        if (mark->row_ >= start_row && mark->row_ < end_row) {
            mark.reset();
        } else if (mark->row_ >= end_row) {
            mark->row_ -= count;
        }
    }
}

void Editor::AdjustMarksSplit(size_t row, size_t column, size_t old_length) {
    (void)column;
    (void)old_length;
    for (auto& mark : marks_) {
        if (mark.has_value() && mark->row_ > row) {
            mark->row_++;
        }
    }
}

void Editor::AdjustMarksJoin(size_t row, size_t old_length) {
    for (auto& mark : marks_) {
        if (!mark.has_value()) {
            continue;
        }
        if (mark->row_ == row + 1) {
            mark->row_ = row;
            mark->column_ += old_length;
        } else if (mark->row_ > row + 1) {
            mark->row_--;
        }
    }
}

void Editor::AdjustMarksCharDeleteRange(Position start, Position end) {
    if (start.row_ == end.row_) {
        return;
    }
    size_t first_row = start.row_;
    size_t last_row = end.row_;
    bool last_survives = last_row < buffer_.GetLineCount() &&
                         end.column_ < buffer_.GetLineAt(last_row).size();
    for (auto& mark : marks_) {
        if (!mark.has_value()) {
            continue;
        }
        if (mark->row_ <= first_row) {
            continue;
        }
        if (mark->row_ < last_row) {
            mark.reset();
        } else if (mark->row_ == last_row) {
            if (last_survives) {
                mark->row_ = first_row;
            } else {
                mark.reset();
            }
        } else {
            mark->row_ -= (last_row - first_row);
        }
    }
}

void Editor::AdjustMarksInsertRowsAfter(size_t row, size_t extra_rows) {
    if (extra_rows == 0) {
        return;
    }
    for (auto& mark : marks_) {
        if (mark.has_value() && mark->row_ > row) {
            mark->row_ += extra_rows;
        }
    }
}

}
