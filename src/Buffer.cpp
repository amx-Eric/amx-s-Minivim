#include <fstream>

#include "Buffer.hpp"

namespace sjtu {

Buffer::Buffer(const std::filesystem::path& path){
    path_ = path;

    if (path.empty()) {
        lines_.emplace_back("");
        return;
    }

    std::ifstream file(path);
    if (!file) {
        lines_.emplace_back("");
        return;
    }
    
    std::string line;
    while (std::getline(file, line)) {
        lines_.push_back(line);
    }

    if (lines_.empty()) {
        lines_.emplace_back("");
    }
    //从path指向的文件构造Buffer,你需要打开文件并且把文件内容填充进Buffer,并正确初始化一些状态.
    //注意path可能为空的边界情况
}

Buffer::Buffer(std::vector<std::string> lines, std::filesystem::path path) {
    lines_ = lines;
    path_ = path;
    if (lines_.empty()) {
        lines_.emplace_back("");
    }
}

std::size_t Buffer::GetLineCount() const {
    return lines_.size();
}

const std::string& Buffer::GetLineAt(std::size_t row) const {
    if (row >= lines_.size()) {
        throw std::out_of_range("Row index out of range");
    }
    return lines_[row];
}


std::string Buffer::GetDisplayName() const {
    //返回文件名,若是新文件,返回"[No Name]"
    if (path_.empty()) {
        return "[No Name]";
    }
    return path_.filename().string();
}

bool Buffer::IsModified() const {
    return modified_;
}

void Buffer::InsertCharacter(std::size_t row, std::size_t column, char value) {
    //在第row行第col列插入一个value, 注意越界检查
    if (row >= lines_.size()) {
        throw std::out_of_range("Row index out of range");
    }
    if (column > lines_[row].size()) {
        throw std::out_of_range("Column index out of range");
    }
    lines_[row].insert(lines_[row].begin() + column, value);
    modified_ = true;
}

void Buffer::EraseCharacter(std::size_t row, std::size_t column) {
    if (row >= lines_.size()) {
        throw std::out_of_range("Row index out of range");
    }
    if (column >= lines_[row].size()) {
        throw std::out_of_range("Column index out of range");
    }
    lines_[row].erase(lines_[row].begin() + column);
    modified_ = true;
}

void Buffer::SplitLine(std::size_t row, std::size_t column) {
    //在第row行第col列分割,即在此处敲了回车键
    if (row >= lines_.size()) {
        throw std::out_of_range("Row index out of range");
    }
    if (column > lines_[row].size()) {
        throw std::out_of_range("Column index out of range");
    }
    std::string new_line = lines_[row].substr(column);
    lines_[row].resize(column);
    lines_.insert(lines_.begin() + row + 1, new_line);
    modified_ = true;
}

void Buffer::JoinLine(std::size_t row) {
    //把第row + 1行合并进第row行
    if (row + 1 >= lines_.size()) {
        throw std::out_of_range("Row index out of range");
    }
    lines_[row] += lines_[row + 1];
    lines_.erase(lines_.begin() + row + 1);
    modified_ = true;
}

void Buffer::Save() {
    //把文件内容保存, 直接调用WriteTo方法
    if (path_.empty()) {
        throw std::runtime_error("No file path for saving");
    }
    WriteTo(path_);
    modified_ = false;
}

void Buffer::SaveAs(const std::filesystem::path& path) {
    path_ = path;
    WriteTo(path_);
    modified_ = false;
}


void Buffer::WriteTo(const std::filesystem::path& path) const {
   //实际将缓冲区中的内容写入path指向的文件中
   std::ofstream file(path);
    if (!file) {
         throw std::runtime_error("Failed to open file for writing");
    }

    // If unmodified and buffer is just one empty line, write empty file
    if (!modified_ && lines_.size() == 1 && lines_[0].empty()) {
        return;
    }

    for (const auto& line : lines_) {
        file << line << '\n';
    }
}

} // namespace sjtu