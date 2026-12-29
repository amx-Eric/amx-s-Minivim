#include "Motion.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

#include "TextLayout.hpp"

namespace sjtu {

namespace {

bool IsSpaceTab(char value) {
    return value == ' ' || value == '\t';
}

bool IsWordChar(char value) {
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
           (value >= '0' && value <= '9') || value == '_';
}

int CharClass(char value, bool big_word) {
    if (big_word) {
        return 1;
    }
    return IsWordChar(value) ? 1 : 2;
}

bool IsSentenceTerminator(char value) {
    return value == '.' || value == '!' || value == '?';
}

bool IsClosingChar(char value) {
    return value == ')' || value == ']' || value == '"' || value == '\'';
}

bool IsBracketOpen(char value) {
    return value == '(' || value == '[' || value == '{';
}

bool IsBracketClose(char value) {
    return value == ')' || value == ']' || value == '}';
}

bool IsBracketChar(char value) {
    return IsBracketOpen(value) || IsBracketClose(value);
}

char MatchingClose(char value) {
    switch (value) {
    case '(':
        return ')';
    case '[':
        return ']';
    case '{':
        return '}';
    default:
        return '\0';
    }
}

char MatchingOpen(char value) {
    switch (value) {
    case ')':
        return '(';
    case ']':
        return '[';
    case '}':
        return '{';
    default:
        return '\0';
    }
}

Position LastCharLastLine(const Buffer& buffer) {
    size_t last = buffer.GetLineCount() - 1;
    const auto& line = buffer.GetLineAt(last);
    return Position{last, line.empty() ? 0 : line.size() - 1};
}

size_t FirstNonBlankGLine(const std::string& line) {
    size_t i = 0;
    while (i < line.size() && IsSpaceTab(line[i])) {
        ++i;
    }
    if (i < line.size()) {
        return i;
    }
    return line.empty() ? 0 : line.size() - 1;
}

size_t FirstNonSpaceOnly(const std::string& line) {
    size_t i = 0;
    while (i < line.size() && line[i] == ' ') {
        ++i;
    }
    if (i < line.size()) {
        return i;
    }
    return line.empty() ? 0 : line.size() - 1;
}

Position ClampNormalPosition(const Buffer& buffer, Position position) {
    const auto& lines = buffer.Lines();
    if (lines.empty()) {
        return Position{0, 0};
    }
    if (position.row_ >= lines.size()) {
        position.row_ = lines.size() - 1;
    }
    const auto& line = lines[position.row_];
    if (line.empty()) {
        position.column_ = 0;
    } else if (position.column_ >= line.size()) {
        position.column_ = line.size() - 1;
    }
    return position;
}

size_t ColumnFromDesired(const Buffer& buffer, size_t row, size_t desired_column) {
    const auto& line = buffer.GetLineAt(row);
    size_t column = RenderColumnToBufferColumn(line, desired_column);
    if (line.empty()) {
        return 0;
    }
    if (column >= line.size()) {
        return line.size() - 1;
    }
    return column;
}

struct WordLists {
    std::vector<Position> starts{};
    std::vector<Position> ends{};
};

WordLists BuildWordLists(const Buffer& buffer, bool big_word, bool empty_in_starts, bool empty_in_ends) {
    WordLists lists;
    const auto& lines = buffer.Lines();
    for (size_t row = 0; row < lines.size(); ++row) {
        const auto& line = lines[row];
        if (line.empty()) {
            if (empty_in_starts) {
                lists.starts.push_back(Position{row, 0});
            }
            if (empty_in_ends) {
                lists.ends.push_back(Position{row, 0});
            }
            continue;
        }
        size_t i = 0;
        while (i < line.size()) {
            if (IsSpaceTab(line[i])) {
                ++i;
                continue;
            }
            size_t start = i;
            int cls = CharClass(line[i], big_word);
            ++i;
            while (i < line.size() && !IsSpaceTab(line[i]) && CharClass(line[i], big_word) == cls) {
                ++i;
            }
            lists.starts.push_back(Position{row, start});
            lists.ends.push_back(Position{row, i - 1});
        }
    }
    return lists;
}

Position StepForwardList(const std::vector<Position>& positions, Position cursor, Position fallback, size_t count) {
    size_t index = 0;
    while (index < positions.size() && !PositionLess(cursor, positions[index])) {
        ++index;
    }
    Position current = cursor;
    for (size_t step = 0; step < count; ++step) {
        if (index >= positions.size()) {
            current = fallback;
            break;
        }
        current = positions[index];
        ++index;
    }
    return current;
}

Position StepBackwardList(const std::vector<Position>& positions, Position cursor, Position fallback, size_t count) {
    std::ptrdiff_t index = static_cast<std::ptrdiff_t>(positions.size()) - 1;
    while (index >= 0 && !PositionLess(positions[static_cast<size_t>(index)], cursor)) {
        --index;
    }
    Position current = cursor;
    for (size_t step = 0; step < count; ++step) {
        if (index < 0) {
            current = fallback;
            break;
        }
        current = positions[static_cast<size_t>(index)];
        --index;
    }
    return current;
}

int VimWordClass(const Buffer& buffer, Position position, bool big_word) {
    const auto& line = buffer.GetLineAt(position.row_);
    if (position.column_ >= line.size()) {
        return 0;
    }
    char value = line[position.column_];
    if (IsSpaceTab(value)) {
        return 0;
    }
    if (big_word) {
        return 1;
    }
    return IsWordChar(value) ? 2 : 1;
}

int VimWordIncrement(const Buffer& buffer, Position& position) {
    const auto& line = buffer.GetLineAt(position.row_);
    if (position.column_ < line.size()) {
        ++position.column_;
        return position.column_ < line.size() ? 0 : 2;
    }
    if (position.row_ + 1 < buffer.GetLineCount()) {
        ++position.row_;
        position.column_ = 0;
        return 1;
    }
    return -1;
}

bool VimForwardWord(const Buffer& buffer, Position& position, bool big_word, size_t count) {
    size_t remaining = count == 0 ? 1 : count;
    size_t last_row = buffer.GetLineCount() - 1;
    while (remaining > 0) {
        --remaining;
        int start_class = VimWordClass(buffer, position, big_word);
        bool last_line = position.row_ == last_row;
        int moved = VimWordIncrement(buffer, position);
        if (moved == -1 || (moved >= 1 && last_line)) {
            return false;
        }
        if (moved >= 1 && remaining == 0) {
            return true;
        }
        if (start_class != 0) {
            while (VimWordClass(buffer, position, big_word) == start_class) {
                moved = VimWordIncrement(buffer, position);
                if (moved == -1 || (moved >= 1 && remaining == 0)) {
                    return true;
                }
            }
        }
        while (VimWordClass(buffer, position, big_word) == 0) {
            if (position.column_ == 0 && buffer.GetLineAt(position.row_).empty()) {
                break;
            }
            moved = VimWordIncrement(buffer, position);
            if (moved == -1 || (moved >= 1 && remaining == 0)) {
                return true;
            }
        }
    }
    return true;
}

struct WordOperatorResult {
    bool linewise{false};
    bool inclusive{false};
    Position target{};
    size_t line_start{0};
    size_t line_end{0};
};

WordOperatorResult ResolveWordOperatorForward(const Buffer& buffer, Position cursor, bool big_word,
                                              size_t count) {
    WordOperatorResult result;
    Position position{cursor.row_, cursor.column_};
    VimForwardWord(buffer, position, big_word, count);
    bool inclusive = false;
    if (PositionLess(cursor, position)) {
        const auto& target_line = buffer.GetLineAt(position.row_);
        if (position.column_ > 0 && position.column_ >= target_line.size()) {
            position.column_ = target_line.size() - 1;
            inclusive = true;
        }
    }
    if (!inclusive && position.column_ == 0 && position.row_ > cursor.row_) {
        --position.row_;
        const auto& start_line = buffer.GetLineAt(cursor.row_);
        size_t prefix = std::min(cursor.column_, start_line.size());
        bool start_in_indent = true;
        for (size_t i = 0; i < prefix; ++i) {
            if (!IsSpaceTab(start_line[i])) {
                start_in_indent = false;
                break;
            }
        }
        if (start_in_indent) {
            result.linewise = true;
            result.line_start = cursor.row_;
            result.line_end = position.row_;
            result.target = cursor;
            return result;
        }
        const auto& previous_line = buffer.GetLineAt(position.row_);
        if (!previous_line.empty()) {
            position.column_ = previous_line.size() - 1;
            inclusive = true;
        } else {
            position.column_ = 0;
        }
    }
    result.target = position;
    result.inclusive = inclusive;
    return result;
}

std::vector<std::string> BuildActiveMask(const Buffer& buffer) {
    const auto& lines = buffer.Lines();
    std::vector<std::string> masks(lines.size());
    for (size_t row = 0; row < lines.size(); ++row) {
        const auto& line = lines[row];
        masks[row].assign(line.size(), '0');
        size_t quotes = 0;
        for (size_t i = 0; i < line.size();) {
            if (line[i] == '\\') {
                i += (i + 1 < line.size()) ? 2 : 1;
                continue;
            }
            if (line[i] == '"') {
                ++quotes;
            }
            ++i;
        }
        bool filter_quotes = (quotes % 2) == 0;
        bool in_quote = false;
        for (size_t i = 0; i < line.size();) {
            if (line[i] == '\\') {
                i += (i + 1 < line.size()) ? 2 : 1;
                continue;
            }
            if (filter_quotes && line[i] == '"') {
                in_quote = !in_quote;
                ++i;
                continue;
            }
            if (!in_quote) {
                masks[row][i] = '1';
            }
            ++i;
        }
    }
    return masks;
}

bool FindMatchingBracket(const Buffer& buffer, Position cursor, Position& match) {
    const auto& lines = buffer.Lines();
    auto masks = BuildActiveMask(buffer);
    size_t row = cursor.row_;
    const auto& line = lines[row];
    if (line.empty()) {
        return false;
    }
    size_t column = std::min(cursor.column_, line.size() - 1);
    char candidate = '\0';
    size_t candidate_column = 0;
    for (size_t c = column; c < line.size(); ++c) {
        if (IsBracketChar(line[c])) {
            candidate = line[c];
            candidate_column = c;
            break;
        }
    }
    if (candidate == '\0' || masks[row][candidate_column] != '1') {
        return false;
    }
    if (IsBracketOpen(candidate)) {
        char open = candidate;
        char close = MatchingClose(candidate);
        size_t depth = 1;
        for (size_t r = row; r < lines.size(); ++r) {
            size_t start = (r == row) ? candidate_column + 1 : 0;
            const auto& current = lines[r];
            for (size_t c = start; c < current.size(); ++c) {
                if (masks[r][c] != '1') {
                    continue;
                }
                if (current[c] == open) {
                    ++depth;
                } else if (current[c] == close) {
                    --depth;
                    if (depth == 0) {
                        match = Position{r, c};
                        return true;
                    }
                }
            }
        }
        return false;
    }
    char close = candidate;
    char open = MatchingOpen(candidate);
    size_t depth = 1;
    std::ptrdiff_t r = static_cast<std::ptrdiff_t>(row);
    std::ptrdiff_t c = static_cast<std::ptrdiff_t>(candidate_column) - 1;
    while (r >= 0) {
        if (c < 0) {
            --r;
            if (r >= 0) {
                c = static_cast<std::ptrdiff_t>(lines[static_cast<size_t>(r)].size()) - 1;
            }
            continue;
        }
        if (masks[static_cast<size_t>(r)][static_cast<size_t>(c)] == '1') {
            char ch = lines[static_cast<size_t>(r)][static_cast<size_t>(c)];
            if (ch == close) {
                ++depth;
            } else if (ch == open) {
                --depth;
                if (depth == 0) {
                    match = Position{static_cast<size_t>(r), static_cast<size_t>(c)};
                    return true;
                }
            }
        }
        --c;
    }
    return false;
}

Position NextLinear(const Buffer& buffer, Position position) {
    const auto& line = buffer.GetLineAt(position.row_);
    if (position.column_ < line.size()) {
        return Position{position.row_, position.column_ + 1};
    }
    if (position.column_ == line.size() && position.row_ + 1 < buffer.GetLineCount()) {
        return Position{position.row_ + 1, 0};
    }
    return position;
}

struct VimPosition {
    size_t row_{0};
    size_t column_{0};
};

bool VimPositionEqual(const VimPosition& left, const VimPosition& right) {
    return left.row_ == right.row_ && left.column_ == right.column_;
}

int VimCharAt(const Buffer& buffer, const VimPosition& position) {
    const auto& line = buffer.GetLineAt(position.row_);
    if (position.column_ < line.size()) {
        return static_cast<unsigned char>(line[position.column_]);
    }
    return 0;
}

int VimInc(const Buffer& buffer, VimPosition& position) {
    const auto& line = buffer.GetLineAt(position.row_);
    if (position.column_ < line.size()) {
        ++position.column_;
        return position.column_ < line.size() ? 0 : 2;
    }
    if (position.row_ + 1 < buffer.GetLineCount()) {
        ++position.row_;
        position.column_ = 0;
        return 1;
    }
    return -1;
}

int VimIncl(const Buffer& buffer, VimPosition& position) {
    int moved = VimInc(buffer, position);
    if (moved >= 1 && position.column_ != 0) {
        moved = VimInc(buffer, position);
    }
    return moved;
}

int VimDec(const Buffer& buffer, VimPosition& position) {
    if (position.column_ > 0) {
        --position.column_;
        return 0;
    }
    if (position.row_ > 0) {
        --position.row_;
        position.column_ = buffer.GetLineAt(position.row_).size();
        return 1;
    }
    return -1;
}

int VimDecl(const Buffer& buffer, VimPosition& position) {
    int moved = VimDec(buffer, position);
    if (moved == 1 && position.column_ != 0) {
        moved = VimDec(buffer, position);
    }
    return moved;
}

bool VimPositionLess(const VimPosition& left, const VimPosition& right) {
    return left.row_ < right.row_ || (left.row_ == right.row_ && left.column_ < right.column_);
}

bool VimInIndent(const Buffer& buffer, const VimPosition& position, size_t extra) {
    const auto& line = buffer.GetLineAt(position.row_);
    size_t first_nonblank = 0;
    while (first_nonblank < line.size() && (line[first_nonblank] == ' ' || line[first_nonblank] == '\t')) {
        ++first_nonblank;
    }
    return first_nonblank >= position.column_ + extra;
}

bool IsSentenceSpaceTab(int value) {
    return value == ' ' || value == '\t';
}

bool IsSentenceClosing(int value) {
    return value >= 0 && value <= 255 && IsClosingChar(static_cast<char>(value));
}

bool IsSentencePunctuation(int value) {
    return value >= 0 && value <= 255 && IsSentenceTerminator(static_cast<char>(value));
}

bool IsSentenceDelimiter(int value) {
    return IsSentencePunctuation(value) || IsSentenceClosing(value);
}

bool InNroffMacro(const std::string& option, const std::string& rest) {
    for (size_t i = 0; i < option.size(); ++i) {
        char m0 = option[i];
        char m1 = i + 1 < option.size() ? option[i + 1] : '\0';
        char s0 = rest.empty() ? '\0' : rest[0];
        char s1 = rest.size() > 1 ? rest[1] : '\0';
        bool first = m0 == s0 || (m0 == ' ' && (s0 == '\0' || s0 == ' '));
        bool second = m1 == s1 || ((m1 == '\0' || m1 == ' ') &&
                                   (s0 == '\0' || s1 == '\0' || s1 == ' '));
        if (first && second) {
            return true;
        }
        ++i;
        if (i >= option.size() || option[i] == '\0') {
            break;
        }
    }
    return false;
}

bool StartParagraph(const Buffer& buffer, size_t row) {
    const auto& line = buffer.GetLineAt(row);
    if (line.empty() || line[0] == '\f') {
        return true;
    }
    if (line[0] == '.') {
        return InNroffMacro("SHNHH HUnhsh", line.substr(1)) ||
               InNroffMacro("IPLPPPQPP TPHPLIPpLpItpplpipbp", line.substr(1));
    }
    return false;
}

int FindSentence(const Buffer& buffer, bool forward, long long count, VimPosition& position) {
    while (count-- > 0) {
        VimPosition previous = position;
        size_t start_row = 0;
        bool noskip = false;
        int c = VimCharAt(buffer, position);
        if (c == 0) {
            do {
                int moved = forward ? VimIncl(buffer, position) : VimDecl(buffer, position);
                if (moved == -1) {
                    break;
                }
            } while (VimCharAt(buffer, position) == 0);
            if (forward) {
                goto found;
            }
        } else if (forward && position.column_ == 0 && StartParagraph(buffer, position.row_)) {
            if (position.row_ + 1 >= buffer.GetLineCount()) {
                return 0;
            }
            ++position.row_;
            position.column_ = 0;
            goto found;
        } else if (!forward) {
            VimDecl(buffer, position);
        }
        {
            bool found_dot = false;
            while (c = VimCharAt(buffer, position), IsSentenceSpaceTab(c) || IsSentenceDelimiter(c)) {
                VimPosition probe = position;
                if (VimDecl(buffer, probe) == -1 ||
                    (buffer.GetLineAt(probe.row_).empty() && forward)) {
                    break;
                }
                if (found_dot) {
                    break;
                }
                if (IsSentencePunctuation(c)) {
                    found_dot = true;
                }
                if (IsSentenceClosing(c) && !IsSentenceDelimiter(VimCharAt(buffer, probe))) {
                    break;
                }
                VimDecl(buffer, position);
            }
        }
        start_row = position.row_;
        for (;;) {
            c = VimCharAt(buffer, position);
            if (c == 0 || (position.column_ == 0 && StartParagraph(buffer, position.row_))) {
                if (!forward && position.row_ != start_row) {
                    ++position.row_;
                }
                break;
            }
            if (IsSentencePunctuation(c)) {
                VimPosition probe = position;
                bool failed = false;
                do {
                    int moved = VimInc(buffer, probe);
                    if (moved == -1) {
                        failed = true;
                        break;
                    }
                    c = VimCharAt(buffer, probe);
                } while (IsSentenceClosing(c));
                if (failed) {
                    c = -1;
                }
                if (c == -1 || IsSentenceSpaceTab(c) || c == 0) {
                    position = probe;
                    if (VimCharAt(buffer, position) == 0) {
                        VimIncl(buffer, position);
                    }
                    break;
                }
            }
            int moved = forward ? VimIncl(buffer, position) : VimDecl(buffer, position);
            if (moved == -1) {
                if (count > 0) {
                    return 0;
                }
                noskip = true;
                break;
            }
        }
found:
        while (!noskip) {
            c = VimCharAt(buffer, position);
            if (!IsSentenceSpaceTab(c)) {
                break;
            }
            if (VimIncl(buffer, position) == -1) {
                break;
            }
        }
        if (VimPositionEqual(previous, position)) {
            int moved = forward ? VimIncl(buffer, position) : VimDecl(buffer, position);
            if (moved == -1) {
                if (count > 0) {
                    return 0;
                }
                break;
            }
            ++count;
        }
    }
    return 1;
}

void FindFirstBlank(const Buffer& buffer, VimPosition& position) {
    while (VimDecl(buffer, position) != -1) {
        if (!IsSentenceSpaceTab(VimCharAt(buffer, position))) {
            VimIncl(buffer, position);
            break;
        }
    }
}

void FindSentenceForward(const Buffer& buffer, long long count, bool at_start_sentence, VimPosition& position) {
    while (count-- > 0) {
        FindSentence(buffer, true, 1, position);
        if (at_start_sentence) {
            FindFirstBlank(buffer, position);
        }
        if (count == 0 || at_start_sentence) {
            VimDecl(buffer, position);
        }
        at_start_sentence = !at_start_sentence;
    }
}

int ObjectWordClass(const Buffer& buffer, const VimPosition& position, bool big_word) {
    int value = VimCharAt(buffer, position);
    if (value == 0 || value == ' ' || value == '\t') {
        return 0;
    }
    if (big_word) {
        return 1;
    }
    return IsWordChar(static_cast<char>(value)) ? 2 : 1;
}

bool ObjectSkipChars(const Buffer& buffer, VimPosition& position, int word_class, bool big_word) {
    while (ObjectWordClass(buffer, position, big_word) == word_class) {
        if (VimInc(buffer, position) == -1) {
            return true;
        }
    }
    return false;
}

void ObjectBackInLine(const Buffer& buffer, VimPosition& position, bool big_word) {
    int word_class = ObjectWordClass(buffer, position, big_word);
    for (;;) {
        if (position.column_ == 0) {
            break;
        }
        VimDec(buffer, position);
        if (ObjectWordClass(buffer, position, big_word) != word_class) {
            VimInc(buffer, position);
            break;
        }
    }
}

bool ObjectEndWord(const Buffer& buffer, VimPosition& position, size_t count, bool big_word, bool stop,
                   bool empty) {
    for (size_t remaining = count; remaining > 0; --remaining) {
        int word_class = ObjectWordClass(buffer, position, big_word);
        if (VimInc(buffer, position) == -1) {
            return false;
        }
        bool skip_dec = false;
        if (ObjectWordClass(buffer, position, big_word) == word_class && word_class != 0) {
            if (ObjectSkipChars(buffer, position, word_class, big_word)) {
                return false;
            }
        } else if (!stop || word_class == 0) {
            while (ObjectWordClass(buffer, position, big_word) == 0) {
                if (empty && position.column_ == 0 && buffer.GetLineAt(position.row_).empty()) {
                    skip_dec = true;
                    break;
                }
                if (VimInc(buffer, position) == -1) {
                    return false;
                }
            }
            if (!skip_dec &&
                ObjectSkipChars(buffer, position, ObjectWordClass(buffer, position, big_word), big_word)) {
                return false;
            }
        }
        if (!skip_dec) {
            VimDec(buffer, position);
        }
        stop = false;
    }
    return true;
}

bool ObjectFwdWord(const Buffer& buffer, VimPosition& position, size_t count, bool big_word, bool eol) {
    long long remaining = static_cast<long long>(count);
    while (remaining-- > 0) {
        int word_class = ObjectWordClass(buffer, position, big_word);
        bool last_line = position.row_ + 1 == buffer.GetLineCount();
        int moved = VimInc(buffer, position);
        if (moved == -1 || (moved >= 1 && last_line)) {
            return false;
        }
        if (moved >= 1 && eol && remaining == 0) {
            return true;
        }
        if (word_class != 0) {
            while (ObjectWordClass(buffer, position, big_word) == word_class) {
                moved = VimInc(buffer, position);
                if (moved == -1 || (moved >= 1 && eol && remaining == 0)) {
                    return true;
                }
            }
        }
        while (ObjectWordClass(buffer, position, big_word) == 0) {
            if (position.column_ == 0 && buffer.GetLineAt(position.row_).empty()) {
                break;
            }
            moved = VimInc(buffer, position);
            if (moved == -1 || (moved >= 1 && eol && remaining == 0)) {
                return true;
            }
        }
    }
    return true;
}

bool ObjectBackWord(const Buffer& buffer, VimPosition& position, size_t count, bool big_word, bool stop) {
    for (size_t remaining = count; remaining > 0; --remaining) {
        int word_class = ObjectWordClass(buffer, position, big_word);
        if (VimDec(buffer, position) == -1) {
            return false;
        }
        bool finished = false;
        if (!stop || word_class == ObjectWordClass(buffer, position, big_word) || word_class == 0) {
            while (ObjectWordClass(buffer, position, big_word) == 0) {
                if (position.column_ == 0 && buffer.GetLineAt(position.row_).empty()) {
                    finished = true;
                    break;
                }
                if (VimDec(buffer, position) == -1) {
                    return true;
                }
            }
            if (!finished) {
                int cls = ObjectWordClass(buffer, position, big_word);
                while (ObjectWordClass(buffer, position, big_word) == cls) {
                    if (VimDec(buffer, position) == -1) {
                        return true;
                    }
                }
            }
        }
        if (!finished) {
            VimInc(buffer, position);
        }
        stop = false;
    }
    return true;
}

bool ObjectBackEndWord(const Buffer& buffer, VimPosition& position, size_t count, bool big_word, bool eol) {
    for (size_t remaining = count; remaining > 0; --remaining) {
        int word_class = ObjectWordClass(buffer, position, big_word);
        int moved = VimDec(buffer, position);
        if (moved == -1) {
            return false;
        }
        if (eol && moved == 1) {
            return true;
        }
        if (word_class != 0) {
            while (ObjectWordClass(buffer, position, big_word) == word_class) {
                moved = VimDec(buffer, position);
                if (moved == -1 || (eol && moved == 1)) {
                    return true;
                }
            }
        }
        while (ObjectWordClass(buffer, position, big_word) == 0) {
            if (position.column_ == 0 && buffer.GetLineAt(position.row_).empty()) {
                break;
            }
            moved = VimDec(buffer, position);
            if (moved == -1 || (eol && moved == 1)) {
                return true;
            }
        }
    }
    return true;
}

bool ObjectOneLeft(VimPosition& position) {
    if (position.column_ > 0) {
        --position.column_;
        return true;
    }
    return false;
}

bool WordObjectInIndent(const Buffer& buffer, Position position) {
    const auto& line = buffer.GetLineAt(position.row_);
    size_t limit = std::min(position.column_, line.size());
    for (size_t i = 0; i < limit; ++i) {
        if (line[i] != ' ' && line[i] != '	') {
            return false;
        }
    }
    return true;
}

size_t WordObjectEndColumn(const Buffer& buffer, Position position, bool inclusive) {
    size_t length = buffer.GetLineAt(position.row_).size();
    size_t column = std::min(position.column_, length);
    if (!inclusive) {
        return column;
    }
    return column < length ? column + 1 : length;
}

MotionOutcome ResolveWordObject(const Buffer& buffer, Position cursor, const MotionSpec& spec, size_t count,
                                bool operator_context) {
    MotionOutcome outcome;
    bool big_word = spec.object_ == TextObjType::WORD;
    bool include = spec.around_;
    size_t wanted = count == 0 ? 1 : count;
    VimPosition position{cursor.row_, cursor.column_};
    VimPosition start_position{0, 0};
    bool inclusive = true;
    bool include_white = false;

    ObjectBackInLine(buffer, position, big_word);
    start_position = position;

    if ((ObjectWordClass(buffer, position, big_word) == 0) == include) {
        if (!ObjectEndWord(buffer, position, 1, big_word, true, true)) {
            if (include && ObjectWordClass(buffer, start_position, big_word) == 0 &&
                cursor.row_ < buffer.GetLineCount()) {
                const auto& line = buffer.GetLineAt(cursor.row_);
                size_t column = std::min(cursor.column_, line.size());
                if (column < line.size()) {
                    bool rest_white = true;
                    for (size_t i = column; i < line.size(); ++i) {
                        if (line[i] != ' ' && line[i] != '\t') {
                            rest_white = false;
                            break;
                        }
                    }
                    if (rest_white) {
                        outcome.ok_ = true;
                        outcome.explicit_range_ = true;
                        outcome.inclusive_ = true;
                        outcome.target_ = Position{cursor.row_, column};
                        outcome.char_start_ = Position{cursor.row_, column};
                        outcome.char_end_ = Position{cursor.row_, line.size()};
                        return outcome;
                    }
                }
            }
            return outcome;
        }
    } else {
        ObjectFwdWord(buffer, position, 1, big_word, true);
        if (position.column_ == 0) {
            VimDecl(buffer, position);
        } else {
            ObjectOneLeft(position);
        }
        if (include) {
            include_white = true;
        }
    }
    --wanted;

    while (wanted > 0) {
        inclusive = true;
        if (VimIncl(buffer, position) == -1) {
            if (operator_context) {
                return outcome;
            }
            include_white = false;
            break;
        }
        if (include != (ObjectWordClass(buffer, position, big_word) == 0)) {
            bool forward_failed = !ObjectFwdWord(buffer, position, 1, big_word, true);
            if (forward_failed && wanted > 1) {
                return outcome;
            }
            if (!ObjectOneLeft(position)) {
                inclusive = false;
            }
        } else {
            if (!ObjectEndWord(buffer, position, 1, big_word, true, true)) {
                return outcome;
            }
        }
        --wanted;
    }

    if (include_white && (ObjectWordClass(buffer, position, big_word) != 0 ||
                          (position.column_ == 0 && !inclusive))) {
        VimPosition saved = position;
        position = start_position;
        if (ObjectOneLeft(position)) {
            ObjectBackInLine(buffer, position, big_word);
            if (ObjectWordClass(buffer, position, big_word) == 0 && position.column_ > 0) {
                start_position = position;
            }
        }
        position = saved;
    }

    Position start{start_position.row_, start_position.column_};
    Position end{position.row_, position.column_};
    if (PositionLess(end, start)) {
        std::swap(start, end);
    }
    bool range_inclusive = inclusive;
    if (operator_context && !range_inclusive && end.column_ == 0 && end.row_ > start.row_) {
        if (WordObjectInIndent(buffer, start)) {
            outcome.ok_ = true;
            outcome.linewise_ = true;
            outcome.line_start_ = start.row_;
            outcome.line_end_ = end.row_ - 1;
            outcome.target_ = start;
            return outcome;
        }
        --end.row_;
        size_t previous_length = buffer.GetLineAt(end.row_).size();
        end.column_ = previous_length;
        if (previous_length > 0) {
            end.column_ = previous_length - 1;
            range_inclusive = true;
        }
    }
    Position end_exclusive{end.row_, WordObjectEndColumn(buffer, end, range_inclusive)};
    outcome.ok_ = true;
    outcome.explicit_range_ = true;
    outcome.inclusive_ = range_inclusive;
    outcome.target_ = start;
    outcome.char_start_ = start;
    outcome.char_end_ = end_exclusive;
    return outcome;
}

MotionOutcome ResolveVisualWordObjectImpl(const Buffer& buffer, Position anchor, Position active,
                                          const MotionSpec& spec, size_t count) {
    MotionOutcome outcome;
    bool big_word = spec.object_ == TextObjType::WORD;
    bool include = spec.around_;
    size_t wanted = count == 0 ? 1 : count;
    VimPosition visual{anchor.row_, anchor.column_};
    VimPosition cursor{active.row_, active.column_};
    VimPosition start_position{0, 0};
    bool inclusive = true;
    bool include_white = false;

    auto finish = [&]() {
        outcome.ok_ = true;
        outcome.visual_positions_ = true;
        outcome.visual_anchor_ = Position{visual.row_, visual.column_};
        outcome.visual_active_ = Position{cursor.row_, cursor.column_};
        outcome.target_ = outcome.visual_active_;
        return outcome;
    };

    if (VimPositionEqual(cursor, visual)) {
        ObjectBackInLine(buffer, cursor, big_word);
        start_position = cursor;
        if ((ObjectWordClass(buffer, cursor, big_word) == 0) == include) {
            if (!ObjectEndWord(buffer, cursor, 1, big_word, true, true)) {
                return finish();
            }
        } else {
            ObjectFwdWord(buffer, cursor, 1, big_word, true);
            if (cursor.column_ == 0) {
                VimDecl(buffer, cursor);
            } else {
                ObjectOneLeft(cursor);
            }
            if (include) {
                include_white = true;
            }
        }
        visual = start_position;
        if (wanted > 0) {
            --wanted;
        }
    }

    while (wanted > 0) {
        inclusive = true;
        if (VimPositionLess(cursor, visual)) {
            if (VimDecl(buffer, cursor) == -1) {
                return finish();
            }
            if (include != (ObjectWordClass(buffer, cursor, big_word) != 0)) {
                if (!ObjectBackWord(buffer, cursor, 1, big_word, true)) {
                    return finish();
                }
            } else {
                if (!ObjectBackEndWord(buffer, cursor, 1, big_word, true)) {
                    return finish();
                }
                (void)VimIncl(buffer, cursor);
            }
        } else {
            if (VimIncl(buffer, cursor) == -1) {
                return finish();
            }
            if (include != (ObjectWordClass(buffer, cursor, big_word) == 0)) {
                if (!ObjectFwdWord(buffer, cursor, 1, big_word, true) && wanted > 1) {
                    return finish();
                }
                if (!ObjectOneLeft(cursor)) {
                    inclusive = false;
                }
            } else {
                if (!ObjectEndWord(buffer, cursor, 1, big_word, true, true)) {
                    return finish();
                }
            }
        }
        --wanted;
    }

    if (include_white && (ObjectWordClass(buffer, cursor, big_word) != 0 ||
                          (cursor.column_ == 0 && !inclusive))) {
        VimPosition saved = cursor;
        cursor = start_position;
        if (ObjectOneLeft(cursor)) {
            ObjectBackInLine(buffer, cursor, big_word);
            if (ObjectWordClass(buffer, cursor, big_word) == 0 && cursor.column_ > 0) {
                visual = cursor;
            }
        }
        cursor = saved;
    }

    return finish();
}

MotionOutcome ResolveSentenceObject(const Buffer& buffer, Position cursor, const MotionSpec& spec, size_t count) {
    MotionOutcome outcome;
    VimPosition start_position{cursor.row_, cursor.column_};
    VimPosition position = start_position;
    VimPosition cursor_position = start_position;
    FindSentence(buffer, true, 1, cursor_position);
    while (IsSentenceSpaceTab(VimCharAt(buffer, position))) {
        VimIncl(buffer, position);
    }
    bool start_blank = false;
    if (VimPositionEqual(position, cursor_position)) {
        start_blank = true;
        FindFirstBlank(buffer, start_position);
    } else {
        start_blank = false;
        FindSentence(buffer, false, 1, cursor_position);
        start_position = cursor_position;
    }
    long long wanted = count > 1000000000ULL ? 1000000000LL : static_cast<long long>(count);
    long long effective = spec.around_ ? wanted * 2 : wanted;
    if (!spec.around_ && start_blank) {
        --effective;
    }
    if (effective > 0) {
        FindSentenceForward(buffer, effective, true, cursor_position);
    } else {
        VimDecl(buffer, cursor_position);
    }
    if (spec.around_) {
        if (start_blank) {
            FindFirstBlank(buffer, cursor_position);
            int c = VimCharAt(buffer, cursor_position);
            if (IsSentenceSpaceTab(c)) {
                VimDecl(buffer, cursor_position);
            }
        } else {
            int c = VimCharAt(buffer, cursor_position);
            if (!IsSentenceSpaceTab(c)) {
                FindFirstBlank(buffer, start_position);
            }
        }
    }
    bool inclusive = VimIncl(buffer, cursor_position) == -1;
    size_t start_row = start_position.row_ < buffer.GetLineCount() ? start_position.row_ : buffer.GetLineCount() - 1;
    size_t start_column = std::min(start_position.column_, buffer.GetLineAt(start_row).size());
    Position start{start_row, start_column};
    size_t end_row = cursor_position.row_ < buffer.GetLineCount() ? cursor_position.row_ : buffer.GetLineCount() - 1;
    size_t end_column = std::min(cursor_position.column_, buffer.GetLineAt(end_row).size());
    Position end{end_row, end_column};
    if (inclusive) {
        end = NextLinear(buffer, end);
    }
    outcome.ok_ = true;
    outcome.explicit_range_ = true;
    outcome.char_start_ = start;
    outcome.char_end_ = end;
    return outcome;
}

bool LineIsWhite(const std::string& line) {
    for (char ch : line) {
        if (ch != ' ' && ch != '\t') {
            return false;
        }
    }
    return true;
}

MotionOutcome ResolveParagraphObject(const Buffer& buffer, Position cursor, const MotionSpec& spec, size_t count) {
    MotionOutcome outcome;
    const auto& lines = buffer.Lines();
    std::ptrdiff_t total = static_cast<std::ptrdiff_t>(lines.size());
    std::ptrdiff_t start = static_cast<std::ptrdiff_t>(cursor.row_);
    bool white_in_front = LineIsWhite(lines[static_cast<size_t>(start)]);
    while (start > 0) {
        bool previous_white = LineIsWhite(lines[static_cast<size_t>(start - 1)]);
        if (white_in_front) {
            if (!previous_white) {
                break;
            }
        } else {
            if (previous_white) {
                break;
            }
        }
        --start;
    }
    std::ptrdiff_t end = start;
    while (end < total && LineIsWhite(lines[static_cast<size_t>(end)])) {
        ++end;
    }
    --end;
    size_t iterations = count == 0 ? 1 : count;
    std::ptrdiff_t remaining = static_cast<std::ptrdiff_t>(iterations);
    bool include = spec.around_;
    if (!include && white_in_front) {
        --remaining;
    }
    while (remaining > 0) {
        --remaining;
        if (end == total - 1) {
            return outcome;
        }
        bool do_white = false;
        if (!include) {
            do_white = LineIsWhite(lines[static_cast<size_t>(end + 1)]);
        }
        if (include || !do_white) {
            ++end;
            while (end < total - 1 && !LineIsWhite(lines[static_cast<size_t>(end + 1)])) {
                ++end;
            }
        }
        if (remaining == 0 && white_in_front && include) {
            break;
        }
        if (include || do_white) {
            while (end < total - 1 && LineIsWhite(lines[static_cast<size_t>(end + 1)])) {
                ++end;
            }
        }
    }
    if (!white_in_front && !LineIsWhite(lines[static_cast<size_t>(end)]) && include) {
        while (start > 0 && LineIsWhite(lines[static_cast<size_t>(start - 1)])) {
            --start;
        }
    }
    if (end < start) {
        return outcome;
    }
    outcome.ok_ = true;
    outcome.explicit_range_ = true;
    outcome.linewise_ = true;
    outcome.line_start_ = static_cast<size_t>(start);
    outcome.line_end_ = static_cast<size_t>(end);
    outcome.target_ = Position{static_cast<size_t>(start), 0};
    outcome.curswant_mode_ = MotionOutcome::CurswantMode::Actual;
    return outcome;
}

std::optional<VimPosition> VimFindMatch(const Buffer& buffer, VimPosition position, char query,
                                         char open, char close, int direction, bool cpo_match) {
    const auto& lines = buffer.Lines();
    char findc = open;
    char initc = close;
    bool backwards = true;
    if (query == close) {
        findc = close;
        initc = open;
        backwards = false;
    }
    if (direction > 0) {
        backwards = false;
    } else if (direction < 0) {
        backwards = true;
    }
    ptrdiff_t count = 0;
    bool inquote = false;
    int do_quotes = -1;
    int start_in_quotes = -1;
    while (true) {
        if (backwards) {
            if (position.column_ == 0) {
                if (position.row_ == 0) {
                    break;
                }
                --position.row_;
                position.column_ = lines[position.row_].size();
                do_quotes = -1;
            } else {
                --position.column_;
            }
        } else {
            const auto& current = lines[position.row_];
            if (position.column_ >= current.size()) {
                if (position.row_ + 1 >= lines.size()) {
                    break;
                }
                ++position.row_;
                position.column_ = 0;
                do_quotes = -1;
            } else {
                ++position.column_;
            }
        }
        const auto& line = lines[position.row_];
        int c = position.column_ < line.size()
                    ? static_cast<unsigned char>(line[position.column_])
                    : 0;
        if (cpo_match) {
            do_quotes = 0;
        } else if (do_quotes == -1) {
            int at_start = do_quotes;
            int quote_count = -1;
            size_t threshold = position.column_ + (backwards ? 1 : 0);
            for (size_t i = 0; i < line.size(); ++i) {
                if (i == threshold) {
                    at_start = quote_count & 1;
                }
                if (line[i] == '"' &&
                    !(i > 0 && line[i - 1] == '\'' && i + 1 < line.size() && line[i + 1] == '\'')) {
                    ++quote_count;
                }
                if (line[i] == '\\' && i + 1 < line.size()) {
                    ++i;
                }
            }
            do_quotes = quote_count & 1;
            if (!do_quotes) {
                inquote = false;
                if (!line.empty() && line.back() == '\\') {
                    do_quotes = 1;
                    if (start_in_quotes == -1) {
                        inquote = true;
                        start_in_quotes = 1;
                    } else if (backwards) {
                        inquote = true;
                    }
                }
                if (position.row_ > 0) {
                    const auto& previous_line = lines[position.row_ - 1];
                    if (!previous_line.empty() && previous_line.back() == '\\') {
                        do_quotes = 1;
                        if (start_in_quotes == -1) {
                            inquote = at_start;
                            if (inquote) {
                                start_in_quotes = 1;
                            }
                        } else if (!backwards) {
                            inquote = true;
                        }
                    }
                }
            }
        }
        if (start_in_quotes == -1) {
            start_in_quotes = 0;
        }
        bool handle_bracket = true;
        if (c == 0) {
            if (position.column_ == 0 || line[position.column_ - 1] != '\\') {
                inquote = false;
                start_in_quotes = 0;
            }
            handle_bracket = false;
        } else if (c == '"') {
            if (do_quotes) {
                ptrdiff_t col = static_cast<ptrdiff_t>(position.column_) - 1;
                while (col >= 0 && line[static_cast<size_t>(col)] == '\\') {
                    --col;
                }
                if (((static_cast<ptrdiff_t>(position.column_) - 1 - col) & 1) == 0) {
                    inquote = !inquote;
                    start_in_quotes = 0;
                }
            }
            handle_bracket = false;
        } else if (c == '\'' && !cpo_match && initc != '\'' && findc != '\'') {
            bool skipped = false;
            if (backwards) {
                if (position.column_ > 1) {
                    if (line[position.column_ - 2] == '\'') {
                        position.column_ -= 2;
                        skipped = true;
                    } else if (line[position.column_ - 2] == '\\' && position.column_ > 2 &&
                               line[position.column_ - 3] == '\'') {
                        position.column_ -= 3;
                        skipped = true;
                    }
                }
            } else if (position.column_ + 1 < line.size()) {
                if (line[position.column_ + 1] == '\\' && position.column_ + 2 < line.size() &&
                    position.column_ + 3 < line.size() && line[position.column_ + 3] == '\'') {
                    position.column_ += 3;
                    skipped = true;
                } else if (position.column_ + 2 < line.size() && line[position.column_ + 2] == '\'') {
                    position.column_ += 2;
                    skipped = true;
                }
            }
            if (skipped) {
                continue;
            }
        }
        if (handle_bracket && (!inquote || start_in_quotes == 1) &&
            (c == initc || c == findc)) {
            int bslcnt = 0;
            size_t col = position.column_;
            while (col > 0 && line[col - 1] == '\\') {
                ++bslcnt;
                --col;
            }
            if ((bslcnt & 1) == 0) {
                if (c == initc) {
                    ++count;
                } else {
                    if (count == 0) {
                        return position;
                    }
                    --count;
                }
            }
        }
    }
    return std::nullopt;
}

MotionOutcome ResolveBracketObject(const Buffer& buffer, Position cursor, const MotionSpec& spec, size_t count,
                                   bool operator_context) {
    MotionOutcome outcome;
    char open = '(';
    char close = ')';
    switch (spec.object_) {
    case TextObjType::Bracket:
        open = '[';
        close = ']';
        break;
    case TextObjType::Brace:
        open = '{';
        close = '}';
        break;
    case TextObjType::Angle:
        open = '<';
        close = '>';
        break;
    default:
        break;
    }
    const auto& lines = buffer.Lines();
    size_t wanted = count == 0 ? 1 : count;
    bool visual = !operator_context;
    VimPosition old_start{cursor.row_, cursor.column_};
    VimPosition old_end = old_start;
    VimPosition search_position = old_start;
    if (open == '{') {
        while (VimInIndent(buffer, search_position, 1)) {
            if (VimInc(buffer, search_position) != 0) {
                break;
            }
        }
    }
    if (VimCharAt(buffer, search_position) == open) {
        ++search_position.column_;
    }

    std::optional<VimPosition> found_opener =
        VimFindMatch(buffer, search_position, open, open, close, 0, true);
    VimPosition opener_position{};
    if (found_opener) {
        opener_position = *found_opener;
        for (size_t remaining = 1; remaining < wanted; ++remaining) {
            std::optional<VimPosition> next =
                VimFindMatch(buffer, opener_position, open, open, close, 0, true);
            if (!next) {
                found_opener.reset();
                break;
            }
            opener_position = *next;
        }
    } else {
        VimPosition loop_search = search_position;
        for (size_t remaining = 0; remaining < wanted; ++remaining) {
            std::optional<VimPosition> next =
                VimFindMatch(buffer, loop_search, open, open, close, 1, true);
            if (!next) {
                found_opener.reset();
                break;
            }
            loop_search = *next;
            opener_position = *next;
            found_opener = next;
        }
    }
    if (!found_opener) {
        return outcome;
    }
    std::optional<VimPosition> found_closer =
        VimFindMatch(buffer, opener_position, close, open, close, 0, false);
    if (!found_closer) {
        return outcome;
    }
    VimPosition closer_position = *found_closer;

    if (spec.around_) {
        outcome.ok_ = true;
        outcome.explicit_range_ = true;
        outcome.char_start_ = Position{opener_position.row_, opener_position.column_};
        outcome.char_end_ = NextCharPosition(buffer, Position{closer_position.row_, closer_position.column_});
        outcome.target_ = Position{opener_position.row_, opener_position.column_};
        outcome.visual_positions_ = visual;
        outcome.visual_anchor_ = Position{opener_position.row_, opener_position.column_};
        Position closer_char{closer_position.row_, closer_position.column_};
        if (closer_position.column_ < lines[closer_position.row_].size()) {
            outcome.visual_active_ = closer_char;
        }
        return outcome;
    }

    VimPosition start_position = opener_position;
    VimPosition end_position = closer_position;
    VimPosition cursor_position = end_position;
    bool sol = false;
    size_t guard = 0;
    while (true) {
        if (++guard > 10000) {
            return outcome;
        }
        VimIncl(buffer, start_position);
        sol = (cursor_position.column_ == 0);
        VimDecl(buffer, cursor_position);
        while (VimInIndent(buffer, cursor_position, 1)) {
            sol = true;
            if (VimDecl(buffer, cursor_position) == -1) {
                break;
            }
        }
        if (visual && VimPositionEqual(start_position, end_position)) {
            return outcome;
        }
        if (visual && !VimPositionLess(start_position, old_start) &&
            !VimPositionLess(old_end, cursor_position) &&
            !VimPositionEqual(start_position, cursor_position)) {
            VimPosition probe = old_start;
            if (VimDecl(buffer, probe) == -1) {
                return outcome;
            }
            std::optional<VimPosition> new_opener =
                VimFindMatch(buffer, probe, open, open, close, 0, false);
            if (!new_opener) {
                return outcome;
            }
            std::optional<VimPosition> new_closer =
                VimFindMatch(buffer, *new_opener, close, open, close, 0, false);
            if (!new_closer) {
                return outcome;
            }
            start_position = *new_opener;
            end_position = *new_closer;
            cursor_position = end_position;
            continue;
        }
        break;
    }

    if (visual) {
        if (sol && VimCharAt(buffer, cursor_position) != 0) {
            VimInc(buffer, cursor_position);
        }
        outcome.ok_ = true;
        outcome.explicit_range_ = true;
        outcome.visual_positions_ = true;
        outcome.visual_anchor_ = Position{start_position.row_, start_position.column_};
        outcome.visual_active_ = Position{cursor_position.row_, cursor_position.column_};
        return outcome;
    }

    bool range_inclusive = false;
    VimPosition range_begin = start_position;
    VimPosition range_finish = cursor_position;
    if (sol) {
        VimIncl(buffer, range_finish);
    } else if (VimPositionLess(range_begin, range_finish) ||
               VimPositionEqual(range_begin, range_finish)) {
        range_inclusive = true;
    } else {
        range_finish = range_begin;
    }
    if (VimPositionLess(range_finish, range_begin)) {
        std::swap(range_begin, range_finish);
    }
    if (!range_inclusive && range_finish.column_ == 0 &&
        range_finish.row_ > range_begin.row_) {
        VimPosition previous_end{range_finish.row_ - 1, 0};
        if (VimInIndent(buffer, range_begin, 0)) {
            outcome.ok_ = true;
            outcome.explicit_range_ = true;
            outcome.linewise_ = true;
            outcome.line_start_ = range_begin.row_;
            outcome.line_end_ = previous_end.row_;
            outcome.target_ = Position{range_begin.row_, range_begin.column_};
            return outcome;
        }
        const auto& previous_line = buffer.GetLineAt(previous_end.row_);
        if (!previous_line.empty()) {
            range_finish = VimPosition{previous_end.row_, previous_line.size()};
            range_inclusive = true;
        } else {
            range_finish = VimPosition{previous_end.row_, 0};
            range_inclusive = false;
        }
    }
    Position range_start{range_begin.row_, range_begin.column_};
    const auto& begin_line = buffer.GetLineAt(range_start.row_);
    if (range_start.column_ > begin_line.size()) {
        range_start.column_ = begin_line.size();
    }
    Position range_end{};
    if (range_inclusive) {
        const auto& finish_line = buffer.GetLineAt(range_finish.row_);
        size_t column = std::min(range_finish.column_, finish_line.size());
        if (column < finish_line.size()) {
            ++column;
        }
        range_end = Position{range_finish.row_, column};
    } else {
        range_end = Position{range_finish.row_, range_finish.column_};
        const auto& finish_line = buffer.GetLineAt(range_finish.row_);
        if (range_end.column_ > finish_line.size()) {
            range_end.column_ = finish_line.size();
        }
    }
    if (!PositionLess(range_start, range_end)) {
        return outcome;
    }
    outcome.ok_ = true;
    outcome.explicit_range_ = true;
    outcome.char_start_ = range_start;
    outcome.char_end_ = range_end;
    outcome.target_ = range_start;
    return outcome;
}

MotionOutcome ResolveQuoteObject(const Buffer& buffer, Position cursor, const MotionSpec& spec, size_t count) {
    MotionOutcome outcome;
    const auto& line = buffer.GetLineAt(cursor.row_);
    if (line.empty()) {
        return outcome;
    }
    char quote = '"';
    if (spec.object_ == TextObjType::SingleQuote) {
        quote = '\'';
    } else if (spec.object_ == TextObjType::Backtick) {
        quote = '`';
    }
    auto escaped_at = [&](size_t position) {
        size_t backslashes = 0;
        size_t index = position;
        while (index > 0 && line[index - 1] == '\\') {
            ++backslashes;
            --index;
        }
        return backslashes % 2 == 1;
    };
    auto is_unescaped_quote = [&](size_t position) {
        return line[position] == quote && !escaped_at(position);
    };

    bool on_quote = cursor.column_ < line.size() && line[cursor.column_] == quote;
    size_t open = 0;
    size_t close = 0;
    bool found = false;

    if (on_quote) {
        size_t i = 0;
        while (i < line.size()) {
            if (is_unescaped_quote(i)) {
                size_t open_pos = i;
                size_t j = i + 1;
                while (j < line.size() && !is_unescaped_quote(j)) {
                    ++j;
                }
                if (j < line.size()) {
                    if (cursor.column_ >= open_pos && cursor.column_ <= j) {
                        open = open_pos;
                        close = j;
                        found = true;
                        break;
                    }
                    i = j + 1;
                } else {
                    ++i;
                }
            } else {
                ++i;
            }
        }
    } else {
        std::ptrdiff_t previous = static_cast<std::ptrdiff_t>(cursor.column_) - 1;
        std::ptrdiff_t open_pos = -1;
        while (previous >= 0) {
            if (is_unescaped_quote(static_cast<size_t>(previous))) {
                open_pos = previous;
                break;
            }
            --previous;
        }
        if (open_pos >= 0) {
            size_t j = static_cast<size_t>(open_pos) + 1;
            while (j < line.size() && !is_unescaped_quote(j)) {
                ++j;
            }
            if (j < line.size()) {
                open = static_cast<size_t>(open_pos);
                close = j;
                found = true;
            }
        } else {
            size_t i = cursor.column_;
            size_t first_open = line.size();
            while (i < line.size()) {
                if (is_unescaped_quote(i)) {
                    first_open = i;
                    break;
                }
                ++i;
            }
            if (first_open < line.size()) {
                size_t j = first_open + 1;
                while (j < line.size() && !is_unescaped_quote(j)) {
                    ++j;
                }
                if (j < line.size()) {
                    open = first_open;
                    close = j;
                    found = true;
                }
            }
        }
    }
    if (!found) {
        return outcome;
    }

    if (spec.around_) {
        Position start{cursor.row_, open};
        Position end{cursor.row_, close + 1};
        size_t scan = close + 1;
        if (scan < line.size() && IsSpaceTab(line[scan])) {
            while (scan < line.size() && IsSpaceTab(line[scan])) {
                ++scan;
            }
            end.column_ = scan;
        } else {
            size_t leading = open;
            while (leading > 0 && IsSpaceTab(line[leading - 1])) {
                --leading;
            }
            start.column_ = leading;
        }
        outcome.char_start_ = start;
        outcome.char_end_ = end;
    } else if (count >= 2) {
        outcome.char_start_ = Position{cursor.row_, open};
        outcome.char_end_ = Position{cursor.row_, close + 1};
    } else {
        outcome.char_start_ = Position{cursor.row_, open + 1};
        outcome.char_end_ = Position{cursor.row_, close};
    }
    outcome.ok_ = true;
    outcome.explicit_range_ = true;
    return outcome;
}

MotionOutcome ResolveVisualBracketObjectImpl(const Buffer& buffer, Position anchor, Position active,
                                             const MotionSpec& spec, size_t count) {
    MotionOutcome outcome;
    char open = '(';
    char close = ')';
    switch (spec.object_) {
    case TextObjType::Bracket:
        open = '[';
        close = ']';
        break;
    case TextObjType::Brace:
        open = '{';
        close = '}';
        break;
    case TextObjType::Angle:
        open = '<';
        close = '>';
        break;
    default:
        break;
    }
    size_t wanted = count == 0 ? 1 : count;
    VimPosition old_pos{active.row_, active.column_};
    VimPosition old_end = old_pos;
    VimPosition old_start = old_end;
    VimPosition cursor = old_pos;
    VimPosition visual{anchor.row_, anchor.column_};
    if (VimPositionEqual(visual, cursor)) {
        if (open == '{') {
            while (VimInIndent(buffer, cursor, 1)) {
                if (VimInc(buffer, cursor) != 0) {
                    break;
                }
            }
        }
        if (VimCharAt(buffer, cursor) == open) {
            ++cursor.column_;
        }
    } else if (VimPositionLess(visual, cursor)) {
        old_start = visual;
        cursor = visual;
    } else {
        old_end = visual;
    }

    std::optional<VimPosition> found_opener =
        VimFindMatch(buffer, cursor, open, open, close, 0, true);
    VimPosition opener_position{};
    if (found_opener) {
        opener_position = *found_opener;
        for (size_t remaining = 1; remaining < wanted; ++remaining) {
            std::optional<VimPosition> next =
                VimFindMatch(buffer, opener_position, open, open, close, 0, true);
            if (!next) {
                found_opener.reset();
                break;
            }
            opener_position = *next;
        }
    } else {
        VimPosition loop_search = cursor;
        for (size_t remaining = 0; remaining < wanted; ++remaining) {
            std::optional<VimPosition> next =
                VimFindMatch(buffer, loop_search, open, open, close, 1, true);
            if (!next) {
                found_opener.reset();
                break;
            }
            loop_search = *next;
            opener_position = *next;
            found_opener = next;
        }
    }
    if (!found_opener) {
        return outcome;
    }
    std::optional<VimPosition> found_closer =
        VimFindMatch(buffer, opener_position, close, open, close, 0, false);
    if (!found_closer) {
        return outcome;
    }
    VimPosition closer_position = *found_closer;
    if (spec.around_) {
        outcome.ok_ = true;
        outcome.explicit_range_ = true;
        outcome.visual_positions_ = true;
        outcome.visual_anchor_ = Position{opener_position.row_, opener_position.column_};
        outcome.visual_active_ = Position{closer_position.row_, closer_position.column_};
        outcome.char_start_ = outcome.visual_anchor_;
        outcome.char_end_ = NextCharPosition(buffer, outcome.visual_active_);
        outcome.target_ = outcome.visual_anchor_;
        return outcome;
    }

    VimPosition start_position = opener_position;
    VimPosition end_position = closer_position;
    VimPosition cursor_position = end_position;
    bool sol = false;
    for (size_t guard = 0; guard < 10000; ++guard) {
        VimIncl(buffer, start_position);
        sol = (cursor_position.column_ == 0);
        VimDecl(buffer, cursor_position);
        while (VimInIndent(buffer, cursor_position, 1)) {
            sol = true;
            if (VimDecl(buffer, cursor_position) == -1) {
                break;
            }
        }
        if (VimPositionEqual(start_position, end_position)) {
            return outcome;
        }
        if (!VimPositionLess(start_position, old_start) &&
            !VimPositionLess(old_end, cursor_position) &&
            !VimPositionEqual(start_position, cursor_position)) {
            VimPosition probe = old_start;
            if (VimDecl(buffer, probe) == -1) {
                return outcome;
            }
            std::optional<VimPosition> new_opener =
                VimFindMatch(buffer, probe, open, open, close, 0, false);
            if (!new_opener) {
                return outcome;
            }
            std::optional<VimPosition> new_closer =
                VimFindMatch(buffer, *new_opener, close, open, close, 0, false);
            if (!new_closer) {
                return outcome;
            }
            start_position = *new_opener;
            end_position = *new_closer;
            cursor_position = end_position;
            continue;
        }
        break;
    }
    if (sol && VimCharAt(buffer, cursor_position) != 0) {
        VimInc(buffer, cursor_position);
    }
    outcome.ok_ = true;
    outcome.explicit_range_ = true;
    outcome.visual_positions_ = true;
    outcome.visual_anchor_ = Position{start_position.row_, start_position.column_};
    outcome.visual_active_ = Position{cursor_position.row_, cursor_position.column_};
    outcome.char_start_ = outcome.visual_anchor_;
    outcome.char_end_ = outcome.visual_active_;
    outcome.target_ = outcome.visual_anchor_;
    return outcome;
}

}

Position NextCharPosition(const Buffer& buffer, Position position) {
    const auto& line = buffer.GetLineAt(position.row_);
    if (line.empty()) {
        return Position{position.row_, 0};
    }
    if (position.column_ < line.size()) {
        return Position{position.row_, position.column_ + 1};
    }
    return Position{position.row_, line.size()};
}

std::optional<Position> FindNextSearch(const Buffer& buffer, const std::string& pattern,
                                       Position cursor, bool forward, size_t count) {
    if (pattern.empty()) {
        return std::nullopt;
    }
    const auto& lines = buffer.Lines();
    std::vector<Position> matches;
    for (size_t row = 0; row < lines.size(); ++row) {
        const auto& line = lines[row];
        if (line.size() < pattern.size()) {
            continue;
        }
        size_t last_start = line.size() - pattern.size();
        for (size_t column = 0; column <= last_start; ++column) {
            if (line.compare(column, pattern.size(), pattern) == 0) {
                matches.push_back(Position{row, column});
            }
        }
    }
    if (matches.empty()) {
        return std::nullopt;
    }
    size_t total = matches.size();
    size_t wanted = count == 0 ? 1 : count;
    size_t offset = (wanted - 1) % total;
    if (forward) {
        size_t index = 0;
        while (index < total && !PositionLess(cursor, matches[index])) {
            ++index;
        }
        if (index >= total) {
            index = 0;
        }
        index = (index + offset) % total;
        return matches[index];
    }
    std::ptrdiff_t index = static_cast<std::ptrdiff_t>(total) - 1;
    while (index >= 0 && !PositionLess(matches[static_cast<size_t>(index)], cursor)) {
        --index;
    }
    size_t base = index < 0 ? total - 1 : static_cast<size_t>(index);
    size_t shift = offset % total;
    size_t result = (base >= shift) ? base - shift : base + total - shift;
    return matches[result];
}

MotionOutcome ResolveVisualWordObject(const Buffer& buffer, Position anchor, Position active,
                                      const MotionSpec& spec, size_t count) {
    return ResolveVisualWordObjectImpl(buffer, anchor, active, spec, count);
}

MotionOutcome ResolveVisualBracketObject(const Buffer& buffer, Position anchor, Position active,
                                         const MotionSpec& spec, size_t count) {
    return ResolveVisualBracketObjectImpl(buffer, anchor, active, spec, count);
}

MotionOutcome ResolveTextObject(const Buffer& buffer, Position cursor, const MotionSpec& spec, size_t count,
                                bool operator_context) {
    switch (spec.object_) {
    case TextObjType::Word:
    case TextObjType::WORD:
        return ResolveWordObject(buffer, cursor, spec, count, operator_context);
    case TextObjType::Sentence:
        return ResolveSentenceObject(buffer, cursor, spec, count);
    case TextObjType::Paragraph:
        return ResolveParagraphObject(buffer, cursor, spec, count);
    case TextObjType::Paren:
    case TextObjType::Bracket:
    case TextObjType::Brace:
    case TextObjType::Angle:
        return ResolveBracketObject(buffer, cursor, spec, count, operator_context);
    case TextObjType::DoubleQuote:
    case TextObjType::SingleQuote:
    case TextObjType::Backtick:
        return ResolveQuoteObject(buffer, cursor, spec, count);
    }
    return MotionOutcome{};
}

MotionOutcome ResolveMotion(const Buffer& buffer, const MotionSpec& spec, size_t count,
                            bool has_explicit_count, Position cursor, const MotionContext& context,
                            bool for_operator, bool visual_mode) {
    MotionOutcome outcome;
    const auto& lines = buffer.Lines();
    size_t last = lines.size() - 1;
    size_t row = cursor.row_;
    const auto& line = lines[row];
    size_t line_len = line.size();
    size_t wanted = count == 0 ? 1 : count;

    switch (spec.kind_) {
    case MotionKind::Left: {
        size_t target_col = (wanted >= cursor.column_) ? 0 : cursor.column_ - wanted;
        if (!for_operator) {
            outcome.ok_ = true;
            if (line_len == 0 || cursor.column_ == 0) {
                outcome.target_ = cursor;
                outcome.curswant_mode_ = MotionOutcome::CurswantMode::Preserve;
            } else {
                outcome.target_ = Position{row, target_col};
                outcome.curswant_mode_ = MotionOutcome::CurswantMode::Actual;
            }
        } else {
            outcome.ok_ = true;
            outcome.target_ = Position{row, target_col};
            outcome.inclusive_ = false;
        }
        return outcome;
    }
    case MotionKind::Right: {
        if (!for_operator) {
            outcome.ok_ = true;
            if (line_len == 0 || cursor.column_ >= line_len - 1) {
                outcome.target_ = cursor;
                outcome.curswant_mode_ = MotionOutcome::CurswantMode::Preserve;
                return outcome;
            }
            size_t remaining = (line_len - 1) - cursor.column_;
            size_t target_col = (wanted >= remaining) ? (line_len - 1) : cursor.column_ + wanted;
            outcome.target_ = Position{row, target_col};
            outcome.curswant_mode_ = MotionOutcome::CurswantMode::Actual;
            return outcome;
        }
        size_t remaining = line_len - cursor.column_;
        size_t target_col = (wanted >= remaining) ? line_len : cursor.column_ + wanted;
        outcome.ok_ = true;
        outcome.target_ = Position{row, target_col};
        outcome.inclusive_ = false;
        return outcome;
    }
    case MotionKind::Down:
    case MotionKind::Up: {
        bool down = spec.kind_ == MotionKind::Down;
        if (for_operator) {
            if (down) {
                if (row >= last) {
                    return outcome;
                }
                size_t target_row = (wanted >= last - row) ? last : row + wanted;
                outcome.ok_ = true;
                outcome.linewise_ = true;
                outcome.explicit_range_ = true;
                outcome.line_start_ = row;
                outcome.line_end_ = target_row;
                outcome.target_ = Position{target_row, ColumnFromDesired(buffer, target_row, context.desired_column_)};
                outcome.curswant_mode_ = MotionOutcome::CurswantMode::Preserve;
            } else {
                if (row == 0) {
                    return outcome;
                }
                size_t target_row = (wanted >= row) ? 0 : row - wanted;
                outcome.ok_ = true;
                outcome.linewise_ = true;
                outcome.explicit_range_ = true;
                outcome.line_start_ = target_row;
                outcome.line_end_ = row;
                outcome.target_ = Position{target_row, ColumnFromDesired(buffer, target_row, context.desired_column_)};
                outcome.curswant_mode_ = MotionOutcome::CurswantMode::Preserve;
            }
            return outcome;
        }
        outcome.ok_ = true;
        outcome.curswant_mode_ = MotionOutcome::CurswantMode::Preserve;
        if (down) {
            if (row >= last) {
                outcome.target_ = cursor;
                return outcome;
            }
            size_t target_row = (wanted >= last - row) ? last : row + wanted;
            outcome.target_ = Position{target_row, ColumnFromDesired(buffer, target_row, context.desired_column_)};
        } else {
            if (row == 0) {
                outcome.target_ = cursor;
                return outcome;
            }
            size_t target_row = (wanted >= row) ? 0 : row - wanted;
            outcome.target_ = Position{target_row, ColumnFromDesired(buffer, target_row, context.desired_column_)};
        }
        return outcome;
    }
    case MotionKind::LineStart: {
        outcome.ok_ = true;
        outcome.target_ = Position{row, 0};
        outcome.inclusive_ = false;
        outcome.curswant_mode_ = MotionOutcome::CurswantMode::Actual;
        return outcome;
    }
    case MotionKind::FirstNonBlank: {
        outcome.ok_ = true;
        outcome.target_ = Position{row, FirstNonSpaceOnly(line)};
        outcome.inclusive_ = false;
        outcome.curswant_mode_ = MotionOutcome::CurswantMode::Actual;
        return outcome;
    }
    case MotionKind::LineEnd: {
        if (row == last && wanted > 1) {
            outcome.ok_ = false;
            outcome.curswant_mode_ = MotionOutcome::CurswantMode::Sentinel;
            outcome.target_ = cursor;
            return outcome;
        }
        size_t target_row = (wanted - 1 >= last - row) ? last : row + (wanted - 1);
        const auto& target_line = lines[target_row];
        size_t target_col = target_line.empty() ? 0 : target_line.size() - 1;
        outcome.ok_ = true;
        outcome.target_ = Position{target_row, target_col};
        outcome.inclusive_ = true;
        outcome.curswant_mode_ = MotionOutcome::CurswantMode::Sentinel;
        return outcome;
    }
    case MotionKind::WordForward:
    case MotionKind::WORDForward: {
        bool big_word = spec.kind_ == MotionKind::WORDForward;
        if (for_operator) {
            WordOperatorResult result = ResolveWordOperatorForward(buffer, cursor, big_word, wanted);
            outcome.ok_ = true;
            if (result.linewise) {
                outcome.linewise_ = true;
                outcome.explicit_range_ = true;
                outcome.line_start_ = result.line_start;
                outcome.line_end_ = result.line_end;
                outcome.target_ = result.target;
            } else {
                outcome.target_ = result.target;
                outcome.inclusive_ = result.inclusive;
            }
            return outcome;
        }
        auto lists = BuildWordLists(buffer, big_word, true, false);
        Position fallback = visual_mode ? Position{last, lines[last].size()} : LastCharLastLine(buffer);
        outcome.ok_ = true;
        outcome.target_ = StepForwardList(lists.starts, cursor, fallback, wanted);
        return outcome;
    }
    case MotionKind::WordEnd:
    case MotionKind::WORDEnd: {
        bool big_word = spec.kind_ == MotionKind::WORDEnd;
        auto lists = BuildWordLists(buffer, big_word, false, false);
        Position fallback = visual_mode ? Position{last, lines[last].size()} : LastCharLastLine(buffer);
        outcome.ok_ = true;
        outcome.target_ = StepForwardList(lists.ends, cursor, fallback, wanted);
        outcome.inclusive_ = true;
        return outcome;
    }
    case MotionKind::WordBackward:
    case MotionKind::WORDBackward: {
        bool big_word = spec.kind_ == MotionKind::WORDBackward;
        auto lists = BuildWordLists(buffer, big_word, true, false);
        outcome.ok_ = true;
        outcome.target_ = StepBackwardList(lists.starts, cursor, Position{0, 0}, wanted);
        outcome.inclusive_ = false;
        return outcome;
    }
    case MotionKind::WordEndBackward:
    case MotionKind::WORDEndBackward: {
        bool big_word = spec.kind_ == MotionKind::WORDEndBackward;
        auto lists = BuildWordLists(buffer, big_word, false, true);
        outcome.target_ = StepBackwardList(lists.ends, cursor, Position{0, 0}, wanted);
        outcome.ok_ = !(for_operator && outcome.target_.row_ == cursor.row_ && outcome.target_.column_ == cursor.column_);
        outcome.inclusive_ = true;
        return outcome;
    }
    case MotionKind::GotoLineFirst:
    case MotionKind::GotoLineLast: {
        size_t target_row = 0;
        if (spec.kind_ == MotionKind::GotoLineFirst) {
            target_row = has_explicit_count ? std::min(wanted - 1, last) : 0;
        } else {
            target_row = has_explicit_count ? std::min(wanted - 1, last) : last;
        }
        size_t target_col = FirstNonBlankGLine(lines[target_row]);
        outcome.ok_ = true;
        outcome.target_ = Position{target_row, target_col};
        outcome.curswant_mode_ = MotionOutcome::CurswantMode::Actual;
        if (for_operator) {
            outcome.linewise_ = true;
            outcome.explicit_range_ = true;
            outcome.line_start_ = std::min(row, target_row);
            outcome.line_end_ = std::max(row, target_row);
        }
        return outcome;
    }
    case MotionKind::Percent: {
        if (has_explicit_count) {
            if (wanted < 1 || wanted > 100) {
                return outcome;
            }
            size_t total = lines.size();
            size_t quotient = total / 100;
            size_t remainder = total % 100;
            size_t value = wanted * quotient + (wanted * remainder + 99) / 100;
            if (value < 1) {
                value = 1;
            }
            size_t target_row = std::min(value - 1, last);
            size_t target_col = FirstNonBlankGLine(lines[target_row]);
            outcome.ok_ = true;
            outcome.target_ = Position{target_row, target_col};
            outcome.curswant_mode_ = MotionOutcome::CurswantMode::Actual;
            if (for_operator) {
                outcome.linewise_ = true;
                outcome.explicit_range_ = true;
                outcome.line_start_ = std::min(row, target_row);
                outcome.line_end_ = std::max(row, target_row);
            }
            return outcome;
        }
        Position match;
        if (!FindMatchingBracket(buffer, cursor, match)) {
            return outcome;
        }
        outcome.ok_ = true;
        outcome.target_ = match;
        outcome.inclusive_ = true;
        return outcome;
    }
    case MotionKind::SearchNext:
    case MotionKind::SearchPrev: {
        if (context.search_ == nullptr || context.search_->pattern.empty()) {
            return outcome;
        }
        bool forward = (spec.kind_ == MotionKind::SearchNext) ? context.search_->forward_ : !context.search_->forward_;
        auto found = FindNextSearch(buffer, context.search_->pattern, cursor, forward, wanted);
        if (!found.has_value()) {
            return outcome;
        }
        outcome.ok_ = true;
        outcome.target_ = *found;
        outcome.inclusive_ = false;
        return outcome;
    }
    case MotionKind::MarkJump: {
        int index = spec.mark_ - 'a';
        if (index < 0 || index >= 26 || context.marks_ == nullptr || !(*context.marks_)[static_cast<size_t>(index)].has_value()) {
            return outcome;
        }
        Position target = ClampNormalPosition(buffer, *(*context.marks_)[static_cast<size_t>(index)]);
        outcome.ok_ = true;
        outcome.target_ = target;
        outcome.inclusive_ = false;
        return outcome;
    }
    case MotionKind::FindChar:
    case MotionKind::TillChar:
    case MotionKind::FindCharBackward:
    case MotionKind::TillCharBackward: {
        char target_char = spec.char_arg_;
        bool forward = spec.kind_ == MotionKind::FindChar || spec.kind_ == MotionKind::TillChar;
        bool till = spec.kind_ == MotionKind::TillChar || spec.kind_ == MotionKind::TillCharBackward;
        if (forward) {
            size_t remaining = wanted;
            size_t found = line_len;
            for (size_t c = cursor.column_ + 1; c < line_len; ++c) {
                if (line[c] == target_char) {
                    --remaining;
                    if (remaining == 0) {
                        found = c;
                        break;
                    }
                }
            }
            if (found == line_len) {
                return outcome;
            }
            size_t target_col = till ? found - 1 : found;
            outcome.ok_ = true;
            outcome.target_ = Position{row, target_col};
            outcome.inclusive_ = true;
            return outcome;
        }
        size_t remaining = wanted;
        std::ptrdiff_t found = -1;
        if (cursor.column_ > 0) {
            for (std::ptrdiff_t c = static_cast<std::ptrdiff_t>(cursor.column_) - 1; c >= 0; --c) {
                if (line[static_cast<size_t>(c)] == target_char) {
                    --remaining;
                    if (remaining == 0) {
                        found = c;
                        break;
                    }
                }
            }
        }
        if (found < 0) {
            return outcome;
        }
        size_t target_col = till ? static_cast<size_t>(found) + 1 : static_cast<size_t>(found);
        outcome.ok_ = true;
        outcome.target_ = Position{row, target_col};
        outcome.inclusive_ = false;
        return outcome;
    }
    case MotionKind::TextObject:
        return ResolveTextObject(buffer, cursor, spec, wanted, for_operator);
    }
    return outcome;
}

}
