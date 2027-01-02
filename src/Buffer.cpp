#include "Buffer.hpp"

#include <fstream>
#include <iterator>
#include <stdexcept>

namespace sjtu {

Buffer::Buffer(const std::filesystem::path& path) : path_(path) {
    lines_ = {std::string()};
    style_ = TrailingStyle::EmptyZero;
    if (!path_.empty()) {
        std::ifstream input(path_, std::ios::binary);
        if (input) {
            std::string content((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
            if (!content.empty()) {
                bool ends_with_newline = content.back() == '\n';
                style_ = ends_with_newline ? TrailingStyle::Normal : TrailingStyle::NoFinalNewline;
                lines_.clear();
                std::string current;
                for (char ch : content) {
                    if (ch == '\n') {
                        lines_.push_back(current);
                        current.clear();
                    } else {
                        current.push_back(ch);
                    }
                }
                if (!ends_with_newline) {
                    lines_.push_back(current);
                }
                if (lines_.empty()) {
                    lines_.push_back(std::string());
                }
            }
        }
    }
    ResetHistory();
}

void Buffer::ResetHistory() {
    history_.clear();
    history_.push_back(BufferState{lines_, Position{}, style_, 0});
    index_ = 0;
    saved_id_ = 0;
    next_id_ = 1;
    modified_ = false;
}

size_t Buffer::GetLineCount() const {
    return lines_.size();
}

const std::string& Buffer::GetLineAt(size_t row) const {
    return lines_.at(row);
}

std::vector<std::string>& Buffer::Lines() {
    return lines_;
}

const std::vector<std::string>& Buffer::Lines() const {
    return lines_;
}

const std::filesystem::path& Buffer::GetPath() const {
    return path_;
}

bool Buffer::HasPath() const {
    return !path_.empty();
}

std::string Buffer::GetDisplayName() const {
    return path_.filename().string();
}

bool Buffer::IsModified() const {
    return modified_;
}

void Buffer::InsertCharacter(size_t row, size_t column, char value) {
    auto& line = lines_.at(row);
    if (column > line.size()) {
        column = line.size();
    }
    line.insert(line.begin() + static_cast<std::ptrdiff_t>(column), value);
    modified_ = true;
    ++version_;
}

void Buffer::EraseCharacter(size_t row, size_t column) {
    auto& line = lines_.at(row);
    if (column < line.size()) {
        line.erase(line.begin() + static_cast<std::ptrdiff_t>(column));
        modified_ = true;
        ++version_;
    }
}

void Buffer::SplitLine(size_t row, size_t column) {
    auto& line = lines_.at(row);
    if (column > line.size()) {
        column = line.size();
    }
    std::string suffix = line.substr(column);
    line.resize(column);
    lines_.insert(lines_.begin() + static_cast<std::ptrdiff_t>(row) + 1, std::move(suffix));
    modified_ = true;
    ++version_;
}

void Buffer::JoinLine(size_t row) {
    if (row + 1 >= lines_.size()) {
        return;
    }
    lines_[row] += lines_[row + 1];
    lines_.erase(lines_.begin() + static_cast<std::ptrdiff_t>(row) + 1);
    modified_ = true;
    ++version_;
}

void Buffer::WriteToPath(const std::filesystem::path& path) const {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw std::runtime_error("Failed to open file for writing");
    }
    if (style_ == TrailingStyle::EmptyZero && lines_.size() == 1 && lines_[0].empty()) {
        output.close();
        if (!output) {
            throw std::runtime_error("Failed to write file");
        }
        return;
    }
    if (style_ == TrailingStyle::NoFinalNewline) {
        for (size_t i = 0; i < lines_.size(); ++i) {
            if (i > 0) {
                output.put('\n');
            }
            output.write(lines_[i].data(), static_cast<std::streamsize>(lines_[i].size()));
        }
    } else {
        for (const auto& line : lines_) {
            output.write(line.data(), static_cast<std::streamsize>(line.size()));
            output.put('\n');
        }
    }
    output.close();
    if (!output) {
        throw std::runtime_error("Failed to write file");
    }
}

void Buffer::Save() {
    if (path_.empty()) {
        throw std::runtime_error("No file path for saving");
    }
    WriteToPath(path_);
    MarkSavedCurrent();
}

void Buffer::SaveAs(const std::filesystem::path& path) {
    WriteToPath(path);
    path_ = path;
    MarkSavedCurrent();
}

void Buffer::LoadFile(const std::filesystem::path& path) {
    path_ = path;
    lines_ = {std::string()};
    style_ = TrailingStyle::EmptyZero;
    if (!path_.empty()) {
        std::ifstream input(path_, std::ios::binary);
        if (input) {
            std::string content((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
            if (!content.empty()) {
                bool ends_with_newline = content.back() == '\n';
                style_ = ends_with_newline ? TrailingStyle::Normal : TrailingStyle::NoFinalNewline;
                lines_.clear();
                std::string current;
                for (char ch : content) {
                    if (ch == '\n') {
                        lines_.push_back(current);
                        current.clear();
                    } else {
                        current.push_back(ch);
                    }
                }
                if (!ends_with_newline) {
                    lines_.push_back(current);
                }
                if (lines_.empty()) {
                    lines_.push_back(std::string());
                }
            }
        }
    }
    ResetHistory();
    ++version_;
}

void Buffer::SetPath(const std::filesystem::path& path) {
    path_ = path;
}

void Buffer::MarkSavedCurrent() {
    saved_id_ = GetCurrentId();
    modified_ = false;
}

size_t Buffer::GetCurrentId() const {
    return history_[index_].id;
}

bool Buffer::PushEdit(Position restore, TrailingStyle style) {
    if (index_ + 1 < history_.size()) {
        history_.resize(index_ + 1);
    }
    BufferState state{lines_, restore, style, next_id_++};
    history_.push_back(std::move(state));
    index_ = history_.size() - 1;
    style_ = history_[index_].style;
    modified_ = history_[index_].id != saved_id_;
    ++version_;
    return modified_;
}

void Buffer::MarkDirty() {
    modified_ = true;
}

std::optional<Position> Buffer::Undo(size_t count) {
    if (count == 0 || index_ == 0) {
        return std::nullopt;
    }
    size_t steps = std::min(count, index_);
    Position restore = history_[index_ - steps + 1].restore;
    index_ -= steps;
    lines_ = history_[index_].lines;
    style_ = history_[index_].style;
    modified_ = history_[index_].id != saved_id_;
    ++version_;
    return restore;
}

std::optional<Position> Buffer::Redo(size_t count) {
    if (index_ + 1 >= history_.size()) {
        return std::nullopt;
    }
    size_t steps = std::min(count, history_.size() - 1 - index_);
    index_ += steps;
    Position restore = history_[index_].restore;
    lines_ = history_[index_].lines;
    style_ = history_[index_].style;
    modified_ = history_[index_].id != saved_id_;
    ++version_;
    return restore;
}

TrailingStyle Buffer::GetStyle() const {
    return style_;
}

size_t Buffer::GetVersion() const {
    return version_;
}

void Buffer::TouchVersion() {
    ++version_;
}

}
